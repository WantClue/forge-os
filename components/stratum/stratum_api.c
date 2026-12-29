/******************************************************************************
 *  *
 * References:
 *  1. Stratum Protocol - [link](https://reference.cash/mining/stratum-protocol)
 *****************************************************************************/

#include "stratum_api.h"
#include "cJSON.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_crt_bundle.h"
#include "utils.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <limits.h>

#define TRANSPORT_TIMEOUT_MS 5000
#define BUFFER_SIZE 1024
static const char * TAG = "stratum_api";

static StratumV1RxBuffer default_rx_buffer = {0};

// MAX_REQUEST_IDS entries (16 KB), in PSRAM
static _Atomic(RequestTiming *) request_timings;

// Allocates on first use. Two pool tasks may get here at the same time.
static RequestTiming* get_request_timings(void) {
    RequestTiming *timings = atomic_load(&request_timings);
    if (timings) return timings;

    RequestTiming *fresh = heap_caps_calloc_prefer(MAX_REQUEST_IDS, sizeof(RequestTiming), 2,
                                                   MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
    if (!fresh) return NULL;
    if (atomic_compare_exchange_strong(&request_timings, &timings, fresh)) return fresh;
    heap_caps_free(fresh);
    return timings;
}

static RequestTiming* get_request_timing(int request_id) {
    if (request_id < 0) return NULL;
    RequestTiming *timings = get_request_timings();
    return timings ? &timings[request_id % MAX_REQUEST_IDS] : NULL;
}

float STRATUM_V1_get_response_time_ms(int request_id, int64_t receive_time_us)
{
    if (request_id < 0) return -1.0;

    RequestTiming *timing = get_request_timing(request_id);
    if (!timing || !timing->tracking) {
        return -1.0;
    }

    float response_time = (receive_time_us - timing->timestamp_us) / 1000.0f;
    timing->tracking = false;
    return response_time;
}

esp_transport_handle_t STRATUM_V1_transport_init(tls_mode tls, char * cert)
{
    esp_transport_handle_t transport;
    if (tls == DISABLED)
    {
        ESP_LOGI(TAG, "TLS disabled, Using TCP transport");
        transport = esp_transport_tcp_init();
    }
    else{
        ESP_LOGI(TAG, "Using TLS transport");
        transport = esp_transport_ssl_init();
        if (transport == NULL) {
            ESP_LOGE(TAG, "Failed to initialize SSL transport");
            return NULL;
        }
        switch(tls){
            case BUNDLED_CRT:
                ESP_LOGI(TAG, "Using default cert bundle");
                esp_transport_ssl_crt_bundle_attach(transport, esp_crt_bundle_attach);
                break;
            case CUSTOM_CRT:
                ESP_LOGI(TAG, "Using custom cert");
                if (cert == NULL) {
                    ESP_LOGE(TAG, "Error: no TLS certificate");
                    esp_transport_destroy(transport);
                    return NULL;
                }
                esp_transport_ssl_set_cert_data(transport, cert, strlen(cert));
                break;
            default:
                ESP_LOGE(TAG, "Invalid TLS mode");
                esp_transport_destroy(transport);
                return NULL;
        }
    }
    return transport;
}

bool STRATUM_V1_initialize_buffer()
{
    if (!STRATUM_V1_initialize_rx_buffer(&default_rx_buffer)) {
        return false;
    }

    RequestTiming *timings = get_request_timings();
    if (timings) {
        memset(timings, 0, MAX_REQUEST_IDS * sizeof(*timings));
    }

    return true;
}

void cleanup_stratum_buffer()
{
    STRATUM_V1_free_rx_buffer(&default_rx_buffer);
}

bool STRATUM_V1_initialize_rx_buffer(StratumV1RxBuffer *rx)
{
    if (rx == NULL) {
        return false;
    }
    rx->json_rpc_buffer = malloc(BUFFER_SIZE);
    rx->json_rpc_buffer_size = BUFFER_SIZE;
    if (rx->json_rpc_buffer == NULL) {
        printf("Error: Failed to allocate memory for buffer\n");
        rx->json_rpc_buffer_size = 0;
        return false;
    }
    memset(rx->json_rpc_buffer, 0, BUFFER_SIZE);
    return true;
}

void STRATUM_V1_free_rx_buffer(StratumV1RxBuffer *rx)
{
    if (rx == NULL) {
        return;
    }
    free(rx->json_rpc_buffer);
    rx->json_rpc_buffer = NULL;
    rx->json_rpc_buffer_size = 0;
}

static void realloc_json_buffer(StratumV1RxBuffer *rx, size_t len)
{
    size_t old, new;

    old = strlen(rx->json_rpc_buffer);
    new = old + len + 1;

    if (new < rx->json_rpc_buffer_size) {
        return;
    }

    new = new + (BUFFER_SIZE - (new % BUFFER_SIZE));
    void * new_sockbuf = realloc(rx->json_rpc_buffer, new);

    if (new_sockbuf == NULL) {
        fprintf(stderr, "Error: realloc failed in recalloc_sock()\n");
        ESP_LOGI(TAG, "Restarting System because of ERROR: realloc failed in recalloc_sock");
        vTaskDelay(1000 / portTICK_PERIOD_MS);
        esp_restart();
    }

    rx->json_rpc_buffer = new_sockbuf;
    memset(rx->json_rpc_buffer + old, 0, new - old);
    rx->json_rpc_buffer_size = new;
}

char * STRATUM_V1_receive_jsonrpc_line(esp_transport_handle_t transport)
{
    if (default_rx_buffer.json_rpc_buffer == NULL) {
        if (!STRATUM_V1_initialize_buffer()) {
            return NULL;
        }
    }
    return STRATUM_V1_receive_jsonrpc_line_ctx(transport, &default_rx_buffer);
}

char * STRATUM_V1_receive_jsonrpc_line_ctx(esp_transport_handle_t transport, StratumV1RxBuffer *rx)
{
    if (rx == NULL) {
        return NULL;
    }
    if (rx->json_rpc_buffer == NULL) {
        if (!STRATUM_V1_initialize_rx_buffer(rx)) {
            return NULL;
        }
    }
    char *line = NULL;
    char recv_buffer[BUFFER_SIZE];
    int nbytes;

    while (!strstr(rx->json_rpc_buffer, "\n")) {
        memset(recv_buffer, 0, BUFFER_SIZE);
        nbytes = esp_transport_read(transport, recv_buffer, BUFFER_SIZE - 1, TRANSPORT_TIMEOUT_MS);
        if (nbytes < 0) {
            const char *err_str;
            switch(nbytes) {
                case ERR_TCP_TRANSPORT_NO_MEM:
                    err_str = "No memory available";
                    break;
                case ERR_TCP_TRANSPORT_CONNECTION_FAILED:
                    err_str = "Connection failed";
                    break;
                case ERR_TCP_TRANSPORT_CONNECTION_CLOSED_BY_FIN:
                    err_str = "Connection closed by peer";
                    break;
                default:
                    err_str = "Unknown error";
                    break;
            }
            ESP_LOGE(TAG, "Error: transport read failed: %s (code: %d)", err_str, nbytes);
            STRATUM_V1_free_rx_buffer(rx);
            return NULL;
        }
        if (nbytes == 0) {
            // App-level read timeout. The pool may simply be quiet between
            // notifies; TCP keepalive (configured in set_socket_options) will
            // drop the socket if the peer is actually dead, surfacing here as
            // nbytes < 0. Keep waiting.
            continue;
        }
        realloc_json_buffer(rx, nbytes);
        strncat(rx->json_rpc_buffer, recv_buffer, nbytes);
    }

    // Extract the line
    size_t buflen = strlen(rx->json_rpc_buffer);
    char *newline_pos = strchr(rx->json_rpc_buffer, '\n');
    if (newline_pos) {
        size_t line_len = newline_pos - rx->json_rpc_buffer;
        line = strndup(rx->json_rpc_buffer, line_len);
        size_t remaining_len = buflen - line_len - 1;
        if (remaining_len > 0) {
            memmove(rx->json_rpc_buffer, newline_pos + 1, remaining_len);
            rx->json_rpc_buffer[remaining_len] = '\0';
        } else {
            rx->json_rpc_buffer[0] = '\0';
        }
    }
    return line;
}

void STRATUM_V1_reset_message(StratumApiV1Message * message)
{
    if (message->error_str) {
        free(message->error_str);
        message->error_str = NULL;
    }
    if (message->extranonce_str) {
        free(message->extranonce_str);
        message->extranonce_str = NULL;
    }
    if (message->mining_notification) {
        // Caller normally takes ownership by NULLing this slot after enqueue.
        // If it's still set when we get here, the notify never made it to the
        // queue and we must free it to avoid a leak.
        STRATUM_V1_free_mining_notify(message->mining_notification);
        message->mining_notification = NULL;
    }
    message->method = STRATUM_UNKNOWN;
    message->message_id = -1;
    message->response_success = false;
    message->new_difficulty = 0;
    message->version_mask = 0;
    message->extranonce_2_len = 0;
}

// Returns the string value of array[index], or NULL when the element is
// missing or is not a JSON string. Every ->valuestring dereference on
// pool-supplied data must go through this: the element *count* being right
// does not stop a peer from putting a number, object or null where a string
// is required, and cJSON leaves valuestring NULL for those.
static const char * json_array_string(const cJSON * array, int index)
{
    cJSON * item = cJSON_GetArrayItem(array, index);
    if (!cJSON_IsString(item)) {
        return NULL;
    }
    return item->valuestring;
}

static bool json_is_integer(const cJSON * item)
{
    if (!cJSON_IsNumber(item)) {
        return false;
    }
    double value = item->valuedouble;
    if (value < (double)INT_MIN || value > (double)INT_MAX) {
        return false;
    }
    return value == (double)(int)value;
}

void STRATUM_V1_parse(StratumApiV1Message * message, const char * stratum_json)
{
    STRATUM_V1_reset_message(message);

    ESP_LOGI(TAG, "rx: %s", stratum_json);

    cJSON * json = cJSON_Parse(stratum_json);
    if (json == NULL) {
        ESP_LOGE(TAG, "Unable to parse stratum message as JSON");
        message->method = STRATUM_UNKNOWN;
        return;
    }

    cJSON * id_json = cJSON_GetObjectItem(json, "id");
    int parsed_id = -1;
    // Integral check matters here too: message_id selects the subscribe-result
    // branch below and separates setup replies from share replies, so a
    // fractional id truncating onto a real one would misroute the message.
    // A rejected id leaves -1, which is the same as a message carrying no id.
    if (json_is_integer(id_json)) {
        parsed_id = id_json->valueint;
    }
    message->message_id = parsed_id;

    cJSON * method_json = cJSON_GetObjectItem(json, "method");
    stratum_method result = STRATUM_UNKNOWN;

    if (method_json != NULL && cJSON_IsString(method_json)) {
        if (strcmp("mining.notify", method_json->valuestring) == 0) {
            result = MINING_NOTIFY;
        } else if (strcmp("mining.set_difficulty", method_json->valuestring) == 0) {
            result = MINING_SET_DIFFICULTY;
        } else if (strcmp("mining.set_version_mask", method_json->valuestring) == 0) {
            result = MINING_SET_VERSION_MASK;
        } else if (strcmp("mining.set_extranonce", method_json->valuestring) == 0) {
            result = MINING_SET_EXTRANONCE;
        } else if (strcmp("client.reconnect", method_json->valuestring) == 0) {
            result = CLIENT_RECONNECT;
        } else if (strcmp("mining.ping", method_json->valuestring) == 0) {
            result = MINING_PING;
        } else {
            ESP_LOGI(TAG, "unhandled method in stratum message: %s", stratum_json);
        }

    } else {
        cJSON * result_json = cJSON_GetObjectItem(json, "result");
        cJSON * error_json = cJSON_GetObjectItem(json, "error");
        cJSON * reject_reason_json = cJSON_GetObjectItem(json, "reject-reason");

        if (result_json == NULL) {
            message->response_success = false;
            message->error_str = strdup("unknown");

        } else if (error_json != NULL && !cJSON_IsNull(error_json)) {
            message->response_success = false;
            message->error_str = strdup("unknown");
            result = STRATUM_RESULT;
            if (cJSON_IsArray(error_json)) {
                int len = cJSON_GetArraySize(error_json);
                if (len >= 2) {
                    cJSON * error_msg = cJSON_GetArrayItem(error_json, 1);
                    if (cJSON_IsString(error_msg)) {
                        free(message->error_str);
                        message->error_str = strdup(cJSON_GetStringValue(error_msg));
                    }
                }
            } else if (cJSON_IsString(error_json)) {
                free(message->error_str);
                message->error_str = strdup(cJSON_GetStringValue(error_json));
            }

        } else if (cJSON_IsBool(result_json)) {
            result = STRATUM_RESULT;
            if (cJSON_IsTrue(result_json)) {
                message->response_success = true;
            } else {
                message->response_success = false;
                message->error_str = strdup("unknown");
                if (cJSON_IsString(reject_reason_json)) {
                    free(message->error_str);
                    message->error_str = strdup(cJSON_GetStringValue(reject_reason_json));
                } else if (cJSON_IsString(error_json)) {
                    free(message->error_str);
                    message->error_str = strdup(cJSON_GetStringValue(error_json));
                }
            }

        } else if (parsed_id == STRATUM_ID_SUBSCRIBE) {
            result = STRATUM_RESULT_SUBSCRIBE;

            cJSON * extranonce2_len_json = cJSON_GetArrayItem(result_json, 2);
            if (!json_is_integer(extranonce2_len_json)) {
                ESP_LOGE(TAG, "Unable to parse extranonce2_len: %s", stratum_json);
                message->response_success = false;
                goto done;
            }
            int extranonce_2_len = extranonce2_len_json->valueint;
            if (extranonce_2_len <= 0) {
                ESP_LOGE(TAG, "Invalid extranonce2_len %d", extranonce_2_len);
                message->response_success = false;
                goto done;
            }
            if (extranonce_2_len > MAX_EXTRANONCE_2_LEN) {
                ESP_LOGW(TAG, "Extranonce_2_len %d exceeds maximum %d, clamping to maximum",
                         extranonce_2_len, MAX_EXTRANONCE_2_LEN);
                extranonce_2_len = MAX_EXTRANONCE_2_LEN;
            }
            message->extranonce_2_len = extranonce_2_len;

            const char * extranonce = json_array_string(result_json, 1);
            if (extranonce == NULL) {
                ESP_LOGE(TAG, "Unable to parse extranonce: %s", stratum_json);
                message->response_success = false;
                goto done;
            }
            message->extranonce_str = strdup(extranonce);
            if (message->extranonce_str == NULL) {
                ESP_LOGE(TAG, "Out of memory copying extranonce");
                message->response_success = false;
                goto done;
            }
            message->response_success = true;

        } else if (parsed_id == STRATUM_ID_CONFIGURE) {
            cJSON * mask = cJSON_GetObjectItem(result_json, "version-rolling.mask");
            if (cJSON_IsString(mask)) {
                result = STRATUM_RESULT_VERSION_MASK;
                message->version_mask = strtoul(mask->valuestring, NULL, 16);
            } else if (mask != NULL) {
                ESP_LOGE(TAG, "version-rolling.mask is not a string: %s", stratum_json);
            } else {
                ESP_LOGI(TAG, "error setting version mask: %s", stratum_json);
            }

        } else {
            ESP_LOGI(TAG, "unhandled result in stratum message: %s", stratum_json);
        }
    }

    message->method = result;

    if (message->method == MINING_NOTIFY) {

        cJSON * params = cJSON_GetObjectItem(json, "params");
        if (!params || !cJSON_IsArray(params)) {
            ESP_LOGE(TAG, "Invalid params in mining.notify");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }
        // mining.notify is a fixed 9-element array: job_id, prevhash, coinb1,
        // coinb2, merkle_branch, version, nbits, ntime, clean_jobs. Accepting 8
        // let a truncated notify through with no clean_jobs flag at all.
        int params_count = cJSON_GetArraySize(params);
        if (params_count < 9) {
            ESP_LOGE(TAG, "Not enough params in mining.notify: %d", params_count);
            message->method = STRATUM_UNKNOWN;
            goto done;
        }

        // Validate the whole message before allocating anything, so a malformed
        // notify can't leave us unwinding a half-built mining_notify.
        const char * job_id_str          = json_array_string(params, 0);
        const char * prev_block_hash_str = json_array_string(params, 1);
        const char * coinbase_1_str      = json_array_string(params, 2);
        const char * coinbase_2_str      = json_array_string(params, 3);
        const char * version_str         = json_array_string(params, 5);
        const char * target_str          = json_array_string(params, 6);
        const char * ntime_str           = json_array_string(params, 7);

        if (job_id_str == NULL || prev_block_hash_str == NULL || coinbase_1_str == NULL ||
            coinbase_2_str == NULL || version_str == NULL || target_str == NULL ||
            ntime_str == NULL) {
            ESP_LOGE(TAG, "Non-string param in mining.notify: %s", stratum_json);
            message->method = STRATUM_UNKNOWN;
            goto done;
        }

        cJSON * merkle_branch = cJSON_GetArrayItem(params, 4);
        if (!merkle_branch || !cJSON_IsArray(merkle_branch)) {
            ESP_LOGE(TAG, "Invalid merkle_branch in mining.notify");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }

        int n_merkle_branches = cJSON_GetArraySize(merkle_branch);
        if (n_merkle_branches > MAX_MERKLE_BRANCHES) {
            ESP_LOGE(TAG, "Too many Merkle branches: %d", n_merkle_branches);
            message->method = STRATUM_UNKNOWN;
            goto done;
        }

        for (int i = 0; i < n_merkle_branches; i++) {
            if (!cJSON_IsString(cJSON_GetArrayItem(merkle_branch, i))) {
                ESP_LOGE(TAG, "Invalid merkle branch element at index %d", i);
                message->method = STRATUM_UNKNOWN;
                goto done;
            }
        }

        // Everything checked out; build the notify. calloc so a partially
        // populated struct is still safe to hand to STRATUM_V1_free_mining_notify.
        mining_notify * new_work = calloc(1, sizeof(mining_notify));
        if (new_work == NULL) {
            ESP_LOGE(TAG, "Out of memory allocating mining_notify");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }

        new_work->job_id = strdup(job_id_str);
        new_work->prev_block_hash = strdup(prev_block_hash_str);
        new_work->coinbase_1 = strdup(coinbase_1_str);
        new_work->coinbase_2 = strdup(coinbase_2_str);
        new_work->n_merkle_branches = n_merkle_branches;
        if (n_merkle_branches > 0) {
            new_work->merkle_branches = malloc(HASH_SIZE * n_merkle_branches);
        }

        if (new_work->job_id == NULL || new_work->prev_block_hash == NULL ||
            new_work->coinbase_1 == NULL || new_work->coinbase_2 == NULL ||
            (n_merkle_branches > 0 && new_work->merkle_branches == NULL)) {
            ESP_LOGE(TAG, "Out of memory building mining.notify");
            message->method = STRATUM_UNKNOWN;
            STRATUM_V1_free_mining_notify(new_work);
            goto done;
        }

        for (int i = 0; i < n_merkle_branches; i++) {
            cJSON * branch = cJSON_GetArrayItem(merkle_branch, i);
            hex2bin(branch->valuestring, new_work->merkle_branches + HASH_SIZE * i, HASH_SIZE);
        }

        new_work->version = strtoul(version_str, NULL, 16);
        new_work->target = strtoul(target_str, NULL, 16);
        new_work->ntime = strtoul(ntime_str, NULL, 16);

        // clean_jobs is params[8] by spec. Reading the *last* element instead
        // meant an 8-element notify picked up ntime, and any pool or proxy that
        // appends fields shifted the read off the real flag.
        cJSON * clean_jobs_item = cJSON_GetArrayItem(params, 8);
        if (!cJSON_IsBool(clean_jobs_item)) {
            // Default to false rather than rejecting: false means "keep the
            // work you have", so a sloppy pool costs us one stale-work cleanup
            // instead of stopping mining altogether.
            ESP_LOGW(TAG, "Non-boolean clean_jobs in mining.notify, assuming false");
        }
        new_work->clean_jobs = cJSON_IsTrue(clean_jobs_item);

        message->mining_notification = new_work;
    } else if (message->method == MINING_SET_DIFFICULTY) {
        cJSON * params = cJSON_GetObjectItem(json, "params");
        cJSON * p0 = params ? cJSON_GetArrayItem(params, 0) : NULL;
        if (p0 == NULL || !cJSON_IsNumber(p0)) {
            ESP_LOGE(TAG, "Invalid params in mining.set_difficulty");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }
        double difficulty = p0->valuedouble;
        message->new_difficulty = difficulty;
    } else if (message->method == MINING_SET_VERSION_MASK) {
        cJSON * params = cJSON_GetObjectItem(json, "params");
        cJSON * p0 = params ? cJSON_GetArrayItem(params, 0) : NULL;
        if (p0 == NULL || !cJSON_IsString(p0)) {
            ESP_LOGE(TAG, "Invalid params in mining.set_version_mask");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }
        uint32_t version_mask = strtoul(p0->valuestring, NULL, 16);
        message->version_mask = version_mask;
    } else if (message->method == MINING_SET_EXTRANONCE) {
        cJSON * params = cJSON_GetObjectItem(json, "params");
        cJSON * p0 = params ? cJSON_GetArrayItem(params, 0) : NULL;
        cJSON * p1 = params ? cJSON_GetArrayItem(params, 1) : NULL;
        if (!cJSON_IsString(p0) || !json_is_integer(p1)) {
            ESP_LOGE(TAG, "Invalid params in mining.set_extranonce");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }
        char * extranonce_str = p0->valuestring;
        int extranonce_2_len = p1->valueint;
        if (extranonce_2_len <= 0) {
            ESP_LOGE(TAG, "Invalid extranonce_2_len %d in mining.set_extranonce", extranonce_2_len);
            message->method = STRATUM_UNKNOWN;
            goto done;
        }
        if (extranonce_2_len > MAX_EXTRANONCE_2_LEN) {
            ESP_LOGW(TAG, "Extranonce_2_len %d exceeds maximum %d, clamping to maximum",
                     extranonce_2_len, MAX_EXTRANONCE_2_LEN);
            extranonce_2_len = MAX_EXTRANONCE_2_LEN;
        }
        message->extranonce_str = strdup(extranonce_str);
        if (message->extranonce_str == NULL) {
            ESP_LOGE(TAG, "Out of memory copying extranonce");
            message->method = STRATUM_UNKNOWN;
            goto done;
        }
        message->extranonce_2_len = extranonce_2_len;
    }
    done:
    cJSON_Delete(json);
}

void STRATUM_V1_free_mining_notify(mining_notify * params)
{
    if (params == NULL) {
        return;
    }
    free(params->job_id);
    free(params->prev_block_hash);
    free(params->coinbase_1);
    free(params->coinbase_2);
    free(params->merkle_branches);
    free(params->merkle_root);
    free(params);
}

static void stamp_tx(int request_id)
{
    if (request_id >= 1) {
        RequestTiming *timing = get_request_timing(request_id);
        if (timing) {
            timing->timestamp_us = esp_timer_get_time();
            timing->tracking = true;
        }
    }
}

static void debug_stratum_tx(const char * msg)
{
    char *newline = strchr(msg, '\n');
    if (newline) {
        ESP_LOGI(TAG, "tx: %.*s", (int)(newline - msg), msg);
    } else {
        ESP_LOGI(TAG, "tx: %s", msg);
    }
}

int STRATUM_V1_subscribe(esp_transport_handle_t transport, int send_uid, const char * model)
{
    char subscribe_msg[BUFFER_SIZE];
    const esp_app_desc_t *app_desc = esp_app_get_description();
    const char *version = app_desc->version;
    snprintf(subscribe_msg, sizeof(subscribe_msg),
        "{\"id\":%d,\"method\":\"mining.subscribe\",\"params\":[\"bitforge/%s/%s\"]}\n",
        send_uid, model, version);
    debug_stratum_tx(subscribe_msg);

    return esp_transport_write(transport, subscribe_msg, strlen(subscribe_msg), TRANSPORT_TIMEOUT_MS);
}

int STRATUM_V1_suggest_difficulty(esp_transport_handle_t transport, int send_uid, uint32_t difficulty)
{
    char difficulty_msg[BUFFER_SIZE];
    snprintf(difficulty_msg, sizeof(difficulty_msg),
        "{\"id\":%d,\"method\":\"mining.suggest_difficulty\",\"params\":[%u]}\n",
        send_uid, (unsigned int)difficulty);
    debug_stratum_tx(difficulty_msg);

    return esp_transport_write(transport, difficulty_msg, strlen(difficulty_msg), TRANSPORT_TIMEOUT_MS);
}

int STRATUM_V1_extranonce_subscribe(esp_transport_handle_t transport, int send_uid)
{
    char extranonce_msg[BUFFER_SIZE];
    snprintf(extranonce_msg, sizeof(extranonce_msg),
        "{\"id\":%d,\"method\":\"mining.extranonce.subscribe\",\"params\":[]}\n",
        send_uid);
    debug_stratum_tx(extranonce_msg);

    return esp_transport_write(transport, extranonce_msg, strlen(extranonce_msg), TRANSPORT_TIMEOUT_MS);
}

int STRATUM_V1_authorize(esp_transport_handle_t transport, int send_uid, const char * username, const char * pass)
{
    char authorize_msg[BUFFER_SIZE];
    snprintf(authorize_msg, sizeof(authorize_msg),
        "{\"id\":%d,\"method\":\"mining.authorize\",\"params\":[\"%s\",\"%s\"]}\n",
        send_uid, username, pass);
    debug_stratum_tx(authorize_msg);

    return esp_transport_write(transport, authorize_msg, strlen(authorize_msg), TRANSPORT_TIMEOUT_MS);
}

int STRATUM_V1_pong(esp_transport_handle_t transport, int message_id)
{
    char pong_msg[BUFFER_SIZE];
    snprintf(pong_msg, sizeof(pong_msg),
        "{\"id\":%d,\"method\":\"pong\",\"params\":[]}\n",
        message_id);
    debug_stratum_tx(pong_msg);

    return esp_transport_write(transport, pong_msg, strlen(pong_msg), TRANSPORT_TIMEOUT_MS);
}

int STRATUM_V1_submit_share(esp_transport_handle_t transport, int send_uid, const char * username, const char * job_id,
                            const char * extranonce_2, const uint32_t ntime,
                            const uint32_t nonce, const uint32_t version_bits)
{
    char submit_msg[BUFFER_SIZE];
    snprintf(submit_msg, sizeof(submit_msg),
        "{\"id\":%d,\"method\":\"mining.submit\",\"params\":[\"%s\",\"%s\",\"%s\",\"%08lx\",\"%08lx\",\"%08lx\"]}\n",
        send_uid, username, job_id, extranonce_2, ntime, nonce, version_bits);
    debug_stratum_tx(submit_msg);

    int ret = esp_transport_write(transport, submit_msg, strlen(submit_msg), TRANSPORT_TIMEOUT_MS);

    stamp_tx(send_uid);

    return ret;
}

int STRATUM_V1_configure_version_rolling(esp_transport_handle_t transport, int send_uid, uint32_t * version_mask)
{
    char configure_msg[BUFFER_SIZE];
    snprintf(configure_msg, sizeof(configure_msg),
        "{\"id\":%d,\"method\":\"mining.configure\",\"params\":[[\"version-rolling\"],{\"version-rolling.mask\":\"ffffffff\"}]}\n",
        send_uid);
    debug_stratum_tx(configure_msg);

    return esp_transport_write(transport, configure_msg, strlen(configure_msg), TRANSPORT_TIMEOUT_MS);
}
