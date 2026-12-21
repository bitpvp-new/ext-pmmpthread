/*
  +----------------------------------------------------------------------+
  | pmmpthread                                                           |
  +----------------------------------------------------------------------+
  | Thread-safe blocking channels                                         |
  +----------------------------------------------------------------------+
 */

#include <src/pmmpthread.h>
#include <src/object.h>
#include <src/store.h>
#include <errno.h>
#include <math.h>
#include <limits.h>
#include <stdint.h>
#include <php_streams.h>
#if PHP_VERSION_ID >= 80300
#include <Zend/zend_hrtime.h>
#endif
#ifdef PHP_WIN32
#include <winsock2.h>
#include <windows.h>
#include <win32/sockets.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <time.h>
#endif

#define PMMPTHREAD_CHANNEL_CLOSED 2
#define PMMPTHREAD_CHANNEL_TIMEOUT 3
#define PMMPTHREAD_CHANNEL_EMPTY 4

#ifdef PHP_WIN32
#define PMMPTHREAD_CHANNEL_INVALID_SOCKET INVALID_SOCKET
#else
#define PMMPTHREAD_CHANNEL_INVALID_SOCKET (-1)
#endif

#if PHP_VERSION_ID >= 80300
#define pmmpthread_hrtime zend_hrtime
#else
static uint64_t pmmpthread_hrtime(void) {
#ifdef PHP_WIN32
	LARGE_INTEGER now;
	LARGE_INTEGER frequency;
	if (QueryPerformanceCounter(&now) != 0 && QueryPerformanceFrequency(&frequency) != 0 && frequency.QuadPart > 0) {
		return (uint64_t)(now.QuadPart / frequency.QuadPart) * 1000000000ULL
			+ (uint64_t)(now.QuadPart % frequency.QuadPart) * 1000000000ULL / (uint64_t)frequency.QuadPart;
	}
	return 0;
#else
	struct timespec now;
	if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
		return (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec;
	}
	return 0;
#endif
}
#endif

static void pmmpthread_channel_socket_close(php_socket_t socket) {
	if (socket == PMMPTHREAD_CHANNEL_INVALID_SOCKET) {
		return;
	}
#ifdef PHP_WIN32
	closesocket(socket);
#else
	close(socket);
#endif
}

static zend_result pmmpthread_channel_socket_nonblocking(php_socket_t socket) {
#ifdef PHP_WIN32
	u_long enabled = 1;
	return ioctlsocket(socket, FIONBIO, &enabled) == 0 ? SUCCESS : FAILURE;
#else
	int flags = fcntl(socket, F_GETFL, 0);
	return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0 ? SUCCESS : FAILURE;
#endif
}

static zend_result pmmpthread_channel_notifier_init(pmmpthread_channel_data_t* channel) {
	if (channel->notifier_initialized) {
		return SUCCESS;
	}
	if (channel->notifier_failed) {
		zend_throw_exception(spl_ce_RuntimeException, "Channel notifier is unavailable", 0);
		return FAILURE;
	}
	php_socket_t pair[2] = {PMMPTHREAD_CHANNEL_INVALID_SOCKET, PMMPTHREAD_CHANNEL_INVALID_SOCKET};
#ifdef HAVE_SOCKETPAIR
#ifdef PHP_WIN32
	int domain = AF_INET;
#else
	int domain = AF_UNIX;
#endif
	if (socketpair(domain, SOCK_STREAM, 0, pair) != 0) {
		channel->notifier_failed = 1;
		zend_throw_exception(spl_ce_RuntimeException, "Failed to create channel notification sockets", 0);
		return FAILURE;
	}
#else
	channel->notifier_failed = 1;
	zend_throw_exception(spl_ce_RuntimeException, "Socket pairs are unavailable in this PHP build", 0);
	return FAILURE;
#endif
	if (pmmpthread_channel_socket_nonblocking(pair[0]) == FAILURE || pmmpthread_channel_socket_nonblocking(pair[1]) == FAILURE) {
		pmmpthread_channel_socket_close(pair[0]);
		pmmpthread_channel_socket_close(pair[1]);
		channel->notifier_failed = 1;
		zend_throw_exception(spl_ce_RuntimeException, "Failed to configure channel notification sockets", 0);
		return FAILURE;
	}
#if defined(SO_NOSIGPIPE) && !defined(PHP_WIN32)
	int no_sigpipe = 1;
	setsockopt(pair[1], SOL_SOCKET, SO_NOSIGPIPE, &no_sigpipe, sizeof(no_sigpipe));
#endif
	channel->notifier_sockets[0] = pair[0];
	channel->notifier_sockets[1] = pair[1];
	channel->notifier_initialized = 1;
	return SUCCESS;
}

static zend_result pmmpthread_channel_notifier_signal(pmmpthread_channel_data_t* channel, zend_bool force) {
	if (!channel->notifier_initialized || channel->notifier_failed || (channel->notifier_pending && !force)) {
		return channel->notifier_failed ? FAILURE : SUCCESS;
	}
	const char signal_byte = 1;
	int flags = 0;
#ifdef MSG_NOSIGNAL
	flags |= MSG_NOSIGNAL;
#endif
	int result = (int)send(channel->notifier_sockets[1], &signal_byte, sizeof(signal_byte), flags);
	if (result == 1) {
		channel->notifier_pending = 1;
		return SUCCESS;
	}
#ifdef PHP_WIN32
	if (php_socket_errno() == WSAEWOULDBLOCK) {
#else
	if (errno == EAGAIN || errno == EWOULDBLOCK) {
#endif
		channel->notifier_pending = 1;
		return SUCCESS;
	}
	channel->notifier_failed = 1;
	return FAILURE;
}

static php_socket_t pmmpthread_channel_socket_duplicate(php_socket_t socket) {
#ifdef PHP_WIN32
	WSAPROTOCOL_INFO protocol_info;
	if (WSADuplicateSocket(socket, GetCurrentProcessId(), &protocol_info) == SOCKET_ERROR) {
		return PMMPTHREAD_CHANNEL_INVALID_SOCKET;
	}
	return WSASocket(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &protocol_info, 0, 0);
#else
	return dup(socket);
#endif
}

static void pmmpthread_channel_notifier_acknowledge_locked(pmmpthread_channel_data_t* channel) {
	if (!channel->notifier_initialized || channel->notifier_failed) {
		return;
	}
	char buffer[128];
	while (recv(channel->notifier_sockets[0], buffer, sizeof(buffer), 0) > 0) {
	}
	channel->notifier_pending = 0;
	if (pmmpthread_store_queue_count(&channel->queue) > 0) {
		pmmpthread_channel_notifier_signal(channel, 0);
	} else if (channel->closed && !channel->notifier_close_sent) {
		channel->notifier_close_sent = 1;
		pmmpthread_channel_notifier_signal(channel, 1);
	}
}

void pmmpthread_channel_data_free(pmmpthread_channel_data_t* channel) {
	if (channel == NULL) {
		return;
	}
	pmmpthread_store_destroy(&channel->queue);
	pmmpthread_channel_socket_close(channel->notifier_sockets[0]);
	pmmpthread_channel_socket_close(channel->notifier_sockets[1]);
	free(channel);
}

static zend_object* pmmpthread_channel_create(zend_class_entry* entry) {
	return pmmpthread_threaded_base_ctor(entry);
}

static zend_result pmmpthread_channel_count(zend_object* object, zend_long* count) {
	pmmpthread_object_t* threaded = PMMPTHREAD_FETCH_TS_FROM(object);
	if (threaded->channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return FAILURE;
	}
	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return FAILURE;
	}
	*count = pmmpthread_store_queue_count(&threaded->channel->queue);
	pmmpthread_monitor_unlock(&threaded->monitor);
	return SUCCESS;
}

static zend_result pmmpthread_channel_timeout_deadline(zend_bool has_timeout, double timeout, uint64_t* deadline) {
	if (!has_timeout) {
		*deadline = 0;
		return SUCCESS;
	}
	if (!isfinite(timeout) || timeout < 0.0) {
		zend_throw_exception(zend_ce_value_error, "Channel timeout must be a finite non-negative number of seconds", 0);
		return FAILURE;
	}
	uint64_t now = pmmpthread_hrtime();
	if (timeout > (double)(UINT64_MAX - now) / 1000000000.0) {
		zend_throw_exception(zend_ce_value_error, "Channel timeout is too large", 0);
		return FAILURE;
	}
	*deadline = now + (uint64_t)(timeout * 1000000000.0);
	return SUCCESS;
}

static long pmmpthread_channel_timeout_remaining(uint64_t deadline) {
	uint64_t now = pmmpthread_hrtime();
	if (now >= deadline) {
		return -1;
	}
	uint64_t remaining = (deadline - now + 999) / 1000;
	return remaining > LONG_MAX ? LONG_MAX : (long)remaining;
}

static zend_result pmmpthread_channel_wait(pmmpthread_object_t* threaded, uint64_t deadline, zend_bool has_timeout) {
	long remaining = 0;
	if (has_timeout) {
		remaining = pmmpthread_channel_timeout_remaining(deadline);
		if (remaining < 0) {
			return FAILURE;
		}
	}
	int result = pmmpthread_monitor_wait(&threaded->monitor, remaining);
	if (result == 0) {
		return SUCCESS;
	}
	if (has_timeout && result == ETIMEDOUT) {
		return pmmpthread_channel_timeout_remaining(deadline) < 0 ? FAILURE : SUCCESS;
	}
	zend_throw_exception(spl_ce_RuntimeException, "Failed while waiting on channel", 0);
	return FAILURE;
}

static zend_result pmmpthread_channel_send(zval* object, zval* value, zend_bool block, uint64_t deadline, zend_bool has_timeout) {
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH_FROM(Z_OBJ_P(object));
	pmmpthread_object_t* threaded = connection->ts_obj;
	pmmpthread_channel_data_t* channel = threaded->channel;
	if (channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return FAILURE;
	}

	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return FAILURE;
	}

	while (1) {
		if (channel->closed) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return FAILURE;
		}

		zend_long count;
		if (pmmpthread_channel_count(&connection->std, &count) == FAILURE) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return FAILURE;
		}

		if (channel->capacity == 0 || count < channel->capacity) {
			zend_result result = pmmpthread_store_queue_write(&channel->queue, &connection->owner, value);
			if (result == SUCCESS) {
				pmmpthread_channel_notifier_signal(channel, 0);
				pmmpthread_monitor_notify(&threaded->monitor);
			}
			pmmpthread_monitor_unlock(&threaded->monitor);
			return result;
		}

		if (!block) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return FAILURE;
		}

		if (pmmpthread_channel_wait(threaded, deadline, has_timeout) == FAILURE) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return FAILURE;
		}
	}
}

static int pmmpthread_channel_receive(zval* object, zval* value, zend_bool block, uint64_t deadline, zend_bool has_timeout) {
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH_FROM(Z_OBJ_P(object));
	pmmpthread_object_t* threaded = connection->ts_obj;
	pmmpthread_channel_data_t* channel = threaded->channel;
	if (channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return FAILURE;
	}

	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return FAILURE;
	}

	while (1) {
		zend_long count;
		if (pmmpthread_channel_count(&connection->std, &count) == FAILURE) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return FAILURE;
		}

		if (count > 0) {
			zend_result result = pmmpthread_store_queue_shift(&channel->queue, value);
			if (result == SUCCESS) {
				if (pmmpthread_store_queue_count(&channel->queue) == 0) {
					pmmpthread_channel_notifier_acknowledge_locked(channel);
				}
				pmmpthread_monitor_notify(&threaded->monitor);
			}
			pmmpthread_monitor_unlock(&threaded->monitor);
			return result;
		}

		if (channel->closed) {
			pmmpthread_channel_notifier_acknowledge_locked(channel);
			pmmpthread_monitor_unlock(&threaded->monitor);
			return PMMPTHREAD_CHANNEL_CLOSED;
		}

		if (!block) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return PMMPTHREAD_CHANNEL_EMPTY;
		}

		if (pmmpthread_channel_wait(threaded, deadline, has_timeout) == FAILURE) {
			pmmpthread_monitor_unlock(&threaded->monitor);
			return EG(exception) ? FAILURE : PMMPTHREAD_CHANNEL_TIMEOUT;
		}
	}
}

ZEND_BEGIN_ARG_INFO_EX(arginfo_pmmpthread_channel_construct, 0, 0, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, capacity, IS_LONG, 0, "0")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_send, 0, 1, IS_VOID, 0)
	ZEND_ARG_TYPE_INFO(0, value, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_try_send, 0, 1, _IS_BOOL, 0)
	ZEND_ARG_TYPE_INFO(0, value, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_receive, 0, 0, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_DOUBLE, 1, "null")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_try_receive, 0, 0, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_close, 0, 0, IS_VOID, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_is_closed, 0, 0, _IS_BOOL, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_is_closed_and_drained, 0, 0, _IS_BOOL, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_count, 0, 0, IS_LONG, 0)
ZEND_END_ARG_INFO()

PHP_METHOD(pmmpthread_Channel, __construct) {
	zend_long capacity = 0;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_LONG(capacity)
	ZEND_PARSE_PARAMETERS_END();

	if (capacity < 0) {
		zend_throw_exception(zend_ce_value_error, "Channel capacity must be greater than or equal to zero", 0);
		return;
	}

	pmmpthread_object_t* threaded = PMMPTHREAD_FETCH_TS;
	if (threaded->channel != NULL) {
		zend_throw_error(NULL, "Channel is already initialized");
		return;
	}

	pmmpthread_channel_data_t* channel = calloc(1, sizeof(pmmpthread_channel_data_t));
	if (channel == NULL) {
		zend_throw_error(NULL, "Failed to initialize channel");
		return;
	}
	channel->capacity = capacity;
	channel->notifier_sockets[0] = PMMPTHREAD_CHANNEL_INVALID_SOCKET;
	channel->notifier_sockets[1] = PMMPTHREAD_CHANNEL_INVALID_SOCKET;
	pmmpthread_store_init(&channel->queue);
	threaded->channel = channel;
}

PHP_METHOD(pmmpthread_Channel, send) {
	zval* value;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_ZVAL(value)
	ZEND_PARSE_PARAMETERS_END();

	if (pmmpthread_channel_send(getThis(), value, 1, 0, 0) == FAILURE && !EG(exception)) {
		zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Cannot send to a closed channel", 0);
	}
}

PHP_METHOD(pmmpthread_Channel, trySend) {
	zval* value;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_ZVAL(value)
	ZEND_PARSE_PARAMETERS_END();

	RETURN_BOOL(pmmpthread_channel_send(getThis(), value, 0, 0, 0) == SUCCESS);
}

PHP_METHOD(pmmpthread_Channel, receive) {
	double timeout = 0.0;
	zend_bool timeout_is_null = 1;
	uint64_t deadline = 0;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_DOUBLE_OR_NULL(timeout, timeout_is_null)
	ZEND_PARSE_PARAMETERS_END();
	zend_bool has_timeout = !timeout_is_null && ZEND_NUM_ARGS() > 0;

	if (pmmpthread_channel_timeout_deadline(has_timeout, timeout, &deadline) == FAILURE) {
		return;
	}
	int result = pmmpthread_channel_receive(getThis(), return_value, 1, deadline, has_timeout);
	if (result != SUCCESS && !EG(exception)) {
		if (result == PMMPTHREAD_CHANNEL_CLOSED) {
			zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Channel is closed and drained", 0);
		} else if (result == PMMPTHREAD_CHANNEL_TIMEOUT) {
			zend_throw_exception(pmmpthread_ce_channel_timeout_exception, "Timed out while waiting to receive from channel", 0);
		} else {
			zend_throw_exception(spl_ce_RuntimeException, "Failed to receive from channel", 0);
		}
	}
}

PHP_METHOD(pmmpthread_Channel, tryReceive) {
	ZEND_PARSE_PARAMETERS_NONE();
	int result = pmmpthread_channel_receive(getThis(), return_value, 0, 0, 0);
	if (result != SUCCESS && !EG(exception)) {
		if (result == PMMPTHREAD_CHANNEL_CLOSED) {
			zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Channel is closed and drained", 0);
		} else if (result == PMMPTHREAD_CHANNEL_EMPTY) {
			zend_throw_exception(spl_ce_UnderflowException, "Channel is empty", 0);
		} else {
			zend_throw_exception(spl_ce_RuntimeException, "Failed to receive from channel", 0);
		}
	}
}

PHP_METHOD(pmmpthread_Channel, close) {
	ZEND_PARSE_PARAMETERS_NONE();
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH;
	pmmpthread_object_t* threaded = connection->ts_obj;
	if (threaded->channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return;
	}
	if (pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_bool was_closed = threaded->channel->closed;
		threaded->channel->closed = 1;
		if (!was_closed && threaded->channel->notifier_initialized) {
			threaded->channel->notifier_close_sent = 1;
			pmmpthread_channel_notifier_signal(threaded->channel, 1);
		}
		pmmpthread_monitor_notify(&threaded->monitor);
		pmmpthread_monitor_unlock(&threaded->monitor);
	} else {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
	}
}

PHP_METHOD(pmmpthread_Channel, isClosed) {
	ZEND_PARSE_PARAMETERS_NONE();
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH;
	pmmpthread_object_t* threaded = connection->ts_obj;
	if (threaded->channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return;
	}
	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return;
	}
	zend_bool closed = threaded->channel->closed;
	pmmpthread_monitor_unlock(&threaded->monitor);
	RETURN_BOOL(closed);
}

PHP_METHOD(pmmpthread_Channel, isClosedAndDrained) {
	ZEND_PARSE_PARAMETERS_NONE();
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH;
	pmmpthread_object_t* threaded = connection->ts_obj;
	if (threaded->channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return;
	}
	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return;
	}
	zend_long count;
	if (pmmpthread_channel_count(&connection->std, &count) == FAILURE) {
		pmmpthread_monitor_unlock(&threaded->monitor);
		return;
	}
	zend_bool result = threaded->channel->closed && count == 0;
	pmmpthread_monitor_unlock(&threaded->monitor);
	RETURN_BOOL(result);
}

PHP_METHOD(pmmpthread_Channel, count) {
	ZEND_PARSE_PARAMETERS_NONE();
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH;
	zend_long count;
	if (pmmpthread_channel_count(&connection->std, &count) == FAILURE) {
		return;
	}
	RETURN_LONG(count);
}

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_get_stream, 0, 0, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_channel_acknowledge, 0, 0, IS_VOID, 0)
ZEND_END_ARG_INFO()

PHP_METHOD(pmmpthread_Channel, getStream) {
	ZEND_PARSE_PARAMETERS_NONE();
	pmmpthread_zend_object_t* connection = PMMPTHREAD_FETCH;
	pmmpthread_object_t* threaded = connection->ts_obj;
	pmmpthread_channel_data_t* channel = threaded->channel;
	if (channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return;
	}
	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return;
	}
	if (pmmpthread_channel_notifier_init(channel) == FAILURE) {
		pmmpthread_monitor_unlock(&threaded->monitor);
		return;
	}
	if (pmmpthread_store_queue_count(&channel->queue) > 0) {
		pmmpthread_channel_notifier_signal(channel, 0);
	} else if (channel->closed && !channel->notifier_close_sent) {
		channel->notifier_close_sent = 1;
		pmmpthread_channel_notifier_signal(channel, 1);
	}
	php_socket_t socket_copy = pmmpthread_channel_socket_duplicate(channel->notifier_sockets[0]);
	pmmpthread_monitor_unlock(&threaded->monitor);
	if (socket_copy == PMMPTHREAD_CHANNEL_INVALID_SOCKET) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to duplicate channel notification stream", 0);
		return;
	}
	php_stream* stream = php_stream_sock_open_from_socket(socket_copy, NULL);
	if (stream == NULL) {
		pmmpthread_channel_socket_close(socket_copy);
		zend_throw_exception(spl_ce_RuntimeException, "Failed to create channel notification stream", 0);
		return;
	}
	php_stream_to_zval(stream, return_value);
}

PHP_METHOD(pmmpthread_Channel, acknowledge) {
	ZEND_PARSE_PARAMETERS_NONE();
	pmmpthread_object_t* threaded = PMMPTHREAD_FETCH_TS;
	pmmpthread_channel_data_t* channel = threaded->channel;
	if (channel == NULL) {
		zend_throw_error(NULL, "Channel was not initialized properly");
		return;
	}
	if (!pmmpthread_monitor_lock(&threaded->monitor)) {
		zend_throw_exception(spl_ce_RuntimeException, "Failed to lock channel", 0);
		return;
	}
	pmmpthread_channel_notifier_acknowledge_locked(channel);
	pmmpthread_monitor_unlock(&threaded->monitor);
}

static zend_result pmmpthread_closure_channel_execute(zval* callback, zval* result, zval* args, int argc) {
	zend_fcall_info fci;
	zend_fcall_info_cache fcc;
	char* error = NULL;
	if (zend_fcall_info_init(callback, 0, &fci, &fcc, NULL, &error) == FAILURE) {
		if (error != NULL) {
			efree(error);
		}
		if (!EG(exception)) {
			zend_throw_exception(spl_ce_RuntimeException, "Unable to execute closure from channel", 0);
		}
		return FAILURE;
	}
	zend_fcall_info_argp(&fci, argc, args);
	fci.retval = result;
	zend_result call_result = zend_call_function(&fci, &fcc);
	zend_fcall_info_args_clear(&fci, 1);
	return call_result;
}

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_closure_channel_send, 0, 1, IS_VOID, 0)
	ZEND_ARG_OBJ_INFO(0, callback, Closure, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_closure_channel_try_send, 0, 1, _IS_BOOL, 0)
	ZEND_ARG_OBJ_INFO(0, callback, Closure, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(arginfo_pmmpthread_closure_channel_receive, 0, 0, Closure, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_DOUBLE, 1, "null")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(arginfo_pmmpthread_closure_channel_try_receive, 0, 0, Closure, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_closure_channel_run, 0, 0, IS_MIXED, 0)
	ZEND_ARG_VARIADIC_TYPE_INFO(0, args, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_closure_channel_run_pending, 0, 0, IS_LONG, 0)
	ZEND_ARG_VARIADIC_TYPE_INFO(0, args, IS_MIXED, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(arginfo_pmmpthread_closure_channel_run_with_timeout, 0, 0, IS_MIXED, 0)
	ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeout, IS_DOUBLE, 1, "null")
	ZEND_ARG_VARIADIC_TYPE_INFO(0, args, IS_MIXED, 0)
ZEND_END_ARG_INFO()

PHP_METHOD(pmmpthread_ClosureChannel, send) {
	zval* callback;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_OBJECT_OF_CLASS(callback, zend_ce_closure)
	ZEND_PARSE_PARAMETERS_END();
	if (pmmpthread_channel_send(getThis(), callback, 1, 0, 0) == FAILURE && !EG(exception)) {
		zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Cannot send to a closed channel", 0);
	}
}

PHP_METHOD(pmmpthread_ClosureChannel, trySend) {
	zval* callback;
	ZEND_PARSE_PARAMETERS_START(1, 1)
		Z_PARAM_OBJECT_OF_CLASS(callback, zend_ce_closure)
	ZEND_PARSE_PARAMETERS_END();
	RETURN_BOOL(pmmpthread_channel_send(getThis(), callback, 0, 0, 0) == SUCCESS);
}

static int pmmpthread_closure_channel_receive_callback(zval* object, zval* callback, double timeout, zend_bool timeout_is_null, zend_bool block) {
	uint64_t deadline = 0;
	zend_bool has_timeout = block && !timeout_is_null;
	if (pmmpthread_channel_timeout_deadline(has_timeout, timeout, &deadline) == FAILURE) {
		return FAILURE;
	}
	return pmmpthread_channel_receive(object, callback, block, deadline, has_timeout);
}

PHP_METHOD(pmmpthread_ClosureChannel, receive) {
	double timeout = 0.0;
	zend_bool timeout_is_null = 1;
	ZEND_PARSE_PARAMETERS_START(0, 1)
		Z_PARAM_OPTIONAL
		Z_PARAM_DOUBLE_OR_NULL(timeout, timeout_is_null)
	ZEND_PARSE_PARAMETERS_END();
	int result = pmmpthread_closure_channel_receive_callback(getThis(), return_value, timeout, timeout_is_null, 1);
	if (result != SUCCESS && !EG(exception)) {
		if (result == PMMPTHREAD_CHANNEL_CLOSED) {
			zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Channel is closed and drained", 0);
		} else if (result == PMMPTHREAD_CHANNEL_TIMEOUT) {
			zend_throw_exception(pmmpthread_ce_channel_timeout_exception, "Timed out while waiting to receive from channel", 0);
		} else {
			zend_throw_exception(spl_ce_RuntimeException, "Failed to receive from channel", 0);
		}
	}
}

PHP_METHOD(pmmpthread_ClosureChannel, tryReceive) {
	ZEND_PARSE_PARAMETERS_NONE();
	int result = pmmpthread_closure_channel_receive_callback(getThis(), return_value, 0.0, 1, 0);
	if (result != SUCCESS && !EG(exception)) {
		if (result == PMMPTHREAD_CHANNEL_CLOSED) {
			zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Channel is closed and drained", 0);
		} else if (result == PMMPTHREAD_CHANNEL_EMPTY) {
			zend_throw_exception(spl_ce_UnderflowException, "Channel is empty", 0);
		} else {
			zend_throw_exception(spl_ce_RuntimeException, "Failed to receive from channel", 0);
		}
	}
}

PHP_METHOD(pmmpthread_ClosureChannel, run) {
	zval* args = NULL;
	int argc = 0;
	zval callback;
	ZVAL_UNDEF(&callback);
	ZEND_PARSE_PARAMETERS_START(0, -1)
		Z_PARAM_VARIADIC('*', args, argc)
	ZEND_PARSE_PARAMETERS_END();
	int result = pmmpthread_closure_channel_receive_callback(getThis(), &callback, 0.0, 1, 1);
	if (result != SUCCESS) {
		if (!EG(exception)) {
			if (result == PMMPTHREAD_CHANNEL_CLOSED) {
				zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Channel is closed and drained", 0);
			} else if (result == PMMPTHREAD_CHANNEL_TIMEOUT) {
				zend_throw_exception(pmmpthread_ce_channel_timeout_exception, "Timed out while waiting to receive from channel", 0);
			} else {
				zend_throw_exception(spl_ce_RuntimeException, "Failed to receive from channel", 0);
			}
		}
		return;
	}
	pmmpthread_closure_channel_execute(&callback, return_value, args, argc);
	zval_ptr_dtor(&callback);
}

PHP_METHOD(pmmpthread_ClosureChannel, runPending) {
	zval* args = NULL;
	int argc = 0;
	ZEND_PARSE_PARAMETERS_START(0, -1)
		Z_PARAM_VARIADIC('*', args, argc)
	ZEND_PARSE_PARAMETERS_END();
	zend_long executed = 0;
	while (1) {
		zval callback, result;
		ZVAL_UNDEF(&callback);
		int receive_result = pmmpthread_closure_channel_receive_callback(getThis(), &callback, 0.0, 1, 0);
		if (receive_result == PMMPTHREAD_CHANNEL_EMPTY || receive_result == PMMPTHREAD_CHANNEL_CLOSED) {
			break;
		}
		if (receive_result != SUCCESS) {
			return;
		}
		ZVAL_UNDEF(&result);
		pmmpthread_closure_channel_execute(&callback, &result, args, argc);
		zval_ptr_dtor(&callback);
		if (!Z_ISUNDEF(result)) {
			zval_ptr_dtor(&result);
		}
		++executed;
		if (EG(exception)) {
			return;
		}
	}
	RETURN_LONG(executed);
}

PHP_METHOD(pmmpthread_ClosureChannel, runWithTimeout) {
	double timeout = 0.0;
	zend_bool timeout_is_null = 1;
	zval* args = NULL;
	int argc = 0;
	zval callback;
	ZVAL_UNDEF(&callback);
	ZEND_PARSE_PARAMETERS_START(0, -1)
		Z_PARAM_OPTIONAL
		Z_PARAM_DOUBLE_OR_NULL(timeout, timeout_is_null)
		Z_PARAM_VARIADIC('*', args, argc)
	ZEND_PARSE_PARAMETERS_END();
	int result = pmmpthread_closure_channel_receive_callback(getThis(), &callback, timeout, timeout_is_null, 1);
	if (result != SUCCESS) {
		if (!EG(exception)) {
			if (result == PMMPTHREAD_CHANNEL_CLOSED) {
				zend_throw_exception(pmmpthread_ce_channel_closed_exception, "Channel is closed and drained", 0);
			} else if (result == PMMPTHREAD_CHANNEL_TIMEOUT) {
				zend_throw_exception(pmmpthread_ce_channel_timeout_exception, "Timed out while waiting to receive from channel", 0);
			} else {
				zend_throw_exception(spl_ce_RuntimeException, "Failed to receive from channel", 0);
			}
		}
		return;
	}
	pmmpthread_closure_channel_execute(&callback, return_value, args, argc);
	zval_ptr_dtor(&callback);
}

static const zend_function_entry pmmpthread_channel_methods[] = {
	PHP_ME(pmmpthread_Channel, __construct, arginfo_pmmpthread_channel_construct, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, send, arginfo_pmmpthread_channel_send, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, trySend, arginfo_pmmpthread_channel_try_send, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, receive, arginfo_pmmpthread_channel_receive, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, tryReceive, arginfo_pmmpthread_channel_try_receive, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, close, arginfo_pmmpthread_channel_close, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, isClosed, arginfo_pmmpthread_channel_is_closed, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, isClosedAndDrained, arginfo_pmmpthread_channel_is_closed_and_drained, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, count, arginfo_pmmpthread_channel_count, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, getStream, arginfo_pmmpthread_channel_get_stream, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, acknowledge, arginfo_pmmpthread_channel_acknowledge, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

static const zend_function_entry pmmpthread_closure_channel_methods[] = {
	PHP_ME(pmmpthread_Channel, __construct, arginfo_pmmpthread_channel_construct, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, send, arginfo_pmmpthread_closure_channel_send, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, trySend, arginfo_pmmpthread_closure_channel_try_send, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, receive, arginfo_pmmpthread_closure_channel_receive, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, tryReceive, arginfo_pmmpthread_closure_channel_try_receive, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, run, arginfo_pmmpthread_closure_channel_run, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, runPending, arginfo_pmmpthread_closure_channel_run_pending, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_ClosureChannel, runWithTimeout, arginfo_pmmpthread_closure_channel_run_with_timeout, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, close, arginfo_pmmpthread_channel_close, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, isClosed, arginfo_pmmpthread_channel_is_closed, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, isClosedAndDrained, arginfo_pmmpthread_channel_is_closed_and_drained, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, count, arginfo_pmmpthread_channel_count, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, getStream, arginfo_pmmpthread_channel_get_stream, ZEND_ACC_PUBLIC)
	PHP_ME(pmmpthread_Channel, acknowledge, arginfo_pmmpthread_channel_acknowledge, ZEND_ACC_PUBLIC)
	PHP_FE_END
};

void pmmpthread_channel_init(void) {
	zend_class_entry ce;
	INIT_CLASS_ENTRY(ce, "pmmp\\thread\\Channel", pmmpthread_channel_methods);
	pmmpthread_ce_channel = zend_register_internal_class_ex(&ce, pmmpthread_ce_thread_safe);
	pmmpthread_ce_channel->create_object = pmmpthread_channel_create;
	pmmpthread_ce_channel->ce_flags |= ZEND_ACC_FINAL | ZEND_ACC_NOT_SERIALIZABLE;
	zend_class_implements(pmmpthread_ce_channel, 1, zend_ce_countable);

	INIT_CLASS_ENTRY(ce, "pmmp\\thread\\ClosureChannel", pmmpthread_closure_channel_methods);
	pmmpthread_ce_closure_channel = zend_register_internal_class_ex(&ce, pmmpthread_ce_thread_safe);
	pmmpthread_ce_closure_channel->create_object = pmmpthread_channel_create;
	pmmpthread_ce_closure_channel->ce_flags |= ZEND_ACC_FINAL | ZEND_ACC_NOT_SERIALIZABLE;
	zend_class_implements(pmmpthread_ce_closure_channel, 1, zend_ce_countable);

	INIT_CLASS_ENTRY(ce, "pmmp\\thread\\ChannelClosedException", NULL);
	pmmpthread_ce_channel_closed_exception = zend_register_internal_class_ex(&ce, spl_ce_RuntimeException);

	INIT_CLASS_ENTRY(ce, "pmmp\\thread\\ChannelTimeoutException", NULL);
	pmmpthread_ce_channel_timeout_exception = zend_register_internal_class_ex(&ce, spl_ce_RuntimeException);
}
