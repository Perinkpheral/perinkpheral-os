/* SPDX-License-Identifier: MIT */
/* A TCP exchange in the simulator: an answer in one raw piece with status 0, a failure, an
 * address the manifest does not list, and no document although the manifest's format is JSON. */
#include <stdbool.h>

#include "host_api.h"

enum { REQUEST_NODE = HOST_REQUEST_FIRST, REQUEST_OTHER, REQUEST_UNLISTED };

static uint8_t document[64];
static int32_t answered, failed, refused, documents;

void app_on_load(void)
{
    document_buffer_set(document, sizeof document);
    kv_get("answered", 8, &answered, sizeof answered);
    kv_get("failed", 6, &failed, sizeof failed);
    kv_get("refused", 7, &refused, sizeof refused);
    kv_get("documents", 9, &documents, sizeof documents);
}

void app_on_data(int32_t request, const uint8_t *data, int32_t length, int32_t flags, int32_t status)
{
    static const char NODE[] = "{{node}}";
    static const char OTHER[] = "tcp://192.168.1.62:6000";
    static const char UNLISTED[] = "tcp://192.168.1.63:5000";
    if (request == 0) {
        /* The refresh poll is due: the application asks. */
        raw_tcp_send(REQUEST_NODE, NODE, sizeof NODE - 1, "ping", 4, 100, 1000);
        raw_tcp_send(REQUEST_OTHER, OTHER, sizeof OTHER - 1, "ping", 4, 100, 1000);
        refused = raw_tcp_send(REQUEST_UNLISTED, UNLISTED, sizeof UNLISTED - 1, "ping", 4, 100, 1000) ==
                  HOST_ERR_ARGUMENT;
        kv_set("refused", 7, &refused, sizeof refused);
        return;
    }
    host_answer_info_t info = { 0 };
    char               type[8];
    bool is_bare = answer_info(&info, sizeof info) == (int32_t)sizeof info && info.length == -1 &&
                   info.content_type[0] == '\0' &&
                   answer_header("Content-Type", 12, 0, type, sizeof type) == HOST_ERR_NOT_FOUND &&
                   answer_item() == -1;
    if (request == REQUEST_NODE && status == 0 && info.status == 0 && is_bare &&
        flags == (HOST_DATA_FIRST | HOST_DATA_LAST) && length == 4 && data[0] == 'p' && data[3] == 'g') {
        answered = 1;
        kv_set("answered", 8, &answered, sizeof answered);
    }
    if (request == REQUEST_OTHER && flags == HOST_DATA_FAILED && status == HOST_FAILED_TIMEOUT &&
        length == 0) {
        failed = 1;
        kv_set("failed", 6, &failed, sizeof failed);
    }
    screen_redraw(HOST_REDRAW_NORMAL);
}

void app_on_document(int32_t request, int32_t format, int32_t status, int32_t length)
{
    (void)format;
    (void)status;
    (void)length;
    if (request >= HOST_REQUEST_FIRST) {
        documents = 1;
        kv_set("documents", 9, &documents, sizeof documents);
    }
}

void app_on_draw(void)
{
    gfx_draw_text(20, 30, HOST_FONT_TEXT, answered ? "Answered" : "Waiting answer", answered ? 8 : 14);
    gfx_draw_text(20, 70, HOST_FONT_TEXT, failed ? "Timeout told" : "Waiting failure", failed ? 12 : 15);
    gfx_draw_text(20, 110, HOST_FONT_TEXT, refused ? "Unlisted refused" : "Unlisted allowed", 16);
    gfx_draw_text(20, 150, HOST_FONT_TEXT, documents ? "Document given" : "No document", documents ? 14 : 11);
}
