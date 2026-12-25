#pragma once
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

typedef int esp_err_t, BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t EventBits_t, TickType_t;
typedef void *TaskHandle_t, *SemaphoreHandle_t;
typedef struct queue *QueueHandle_t;
typedef struct events *EventGroupHandle_t;
enum { ESP_OK, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_NOT_FOUND = 0x105 };
enum { pdFALSE, pdTRUE, pdPASS = 1 };
#define BIT0 1
#define BIT1 2
#define BIT2 4
#define BIT3 8
#define BIT4 16
#define BIT5 32
#define BIT6 64
#define BIT7 128
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(TickType_t ms);

typedef pthread_mutex_t portMUX_TYPE;
#define portENTER_CRITICAL(lock) pthread_mutex_lock(lock)
#define portEXIT_CRITICAL(lock) pthread_mutex_unlock(lock)

QueueHandle_t queue_new(int depth, size_t size);
void queue_delete(QueueHandle_t q);
int xQueueSend(QueueHandle_t q, const void *item, TickType_t wait);
int xQueueReceive(QueueHandle_t q, void *item, TickType_t wait);
int xQueuePeek(QueueHandle_t q, void *item, TickType_t wait);
unsigned uxQueueMessagesWaiting(QueueHandle_t q);
#define xSemaphoreGive(semaphore) ((void)(semaphore))
EventBits_t xEventGroupGetBits(EventGroupHandle_t e);
EventBits_t xEventGroupSetBits(EventGroupHandle_t e, EventBits_t bits);     /* the bits after, */
EventBits_t xEventGroupClearBits(EventGroupHandle_t e, EventBits_t bits);   /* and before */

#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_8BIT 0
#define heap_caps_malloc(size, caps) malloc(size)
#define heap_caps_calloc(n, size, caps) calloc(n, size)
void esp_fill_random(void *out, size_t len);
#define ESP_LOGE(tag, ...) ESP_LOGD(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) ESP_LOGD(tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) ESP_LOGD(tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) do { (void)(tag); if (0) printf(__VA_ARGS__); } while (0)

/* "TLS": a byte each way, then the plain text. */
#define MBEDTLS_VERSION_MAJOR 4
enum { MBEDTLS_ERR_SSL_WANT_READ = -0x6900, MBEDTLS_ERR_SSL_WANT_WRITE = -0x6880, MBEDTLS_ERR_NET_CONN_RESET = -0x50,
       MBEDTLS_ERR_NET_RECV_FAILED = -0x4c, MBEDTLS_ERR_NET_SEND_FAILED = -0x4e, MBEDTLS_ERR_NET_INVALID_CONTEXT = -0x45,
       MBEDTLS_SSL_IS_CLIENT = 0, MBEDTLS_SSL_TRANSPORT_STREAM = 0, MBEDTLS_SSL_PRESET_DEFAULT = 0,
       MBEDTLS_SSL_VERIFY_REQUIRED = 2, MBEDTLS_SSL_VERSION_TLS1_2 = 0x303 };
typedef struct { void *memory; } mbedtls_ssl_config;
typedef struct {
    void *memory;
    int *fd, said, busy;
    int (*send)(void *, const unsigned char *, size_t);
    int (*recv)(void *, unsigned char *, size_t);
} mbedtls_ssl_context;
void mbedtls_ssl_init(mbedtls_ssl_context *ssl);
void mbedtls_ssl_free(mbedtls_ssl_context *ssl);
void mbedtls_ssl_config_init(mbedtls_ssl_config *conf);
void mbedtls_ssl_config_free(mbedtls_ssl_config *conf);
int mbedtls_ssl_config_defaults(mbedtls_ssl_config *conf, int endpoint, int transport, int preset);
int mbedtls_ssl_setup(mbedtls_ssl_context *ssl, const mbedtls_ssl_config *conf);
int mbedtls_ssl_handshake(mbedtls_ssl_context *ssl);
int mbedtls_ssl_read(mbedtls_ssl_context *ssl, unsigned char *out, size_t len);
int mbedtls_ssl_write(mbedtls_ssl_context *ssl, const unsigned char *data, size_t len);
void mbedtls_ssl_set_bio(mbedtls_ssl_context *ssl, void *ctx, int (*send)(void *, const unsigned char *, size_t),
                         int (*recv)(void *, unsigned char *, size_t), void *recv_timeout);
#define mbedtls_ssl_set_hostname(ssl, name) 0
#define mbedtls_ssl_conf_authmode(conf, mode) ((void)0)
#define mbedtls_ssl_conf_max_tls_version(conf, version) ((void)0)
#define mbedtls_ssl_get_verify_result(ssl) 0
#define mbedtls_ssl_close_notify(ssl) ((void)0)
#define esp_crt_bundle_attach(conf) ESP_OK
