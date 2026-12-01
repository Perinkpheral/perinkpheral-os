/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Checks a module's bytes before the interpreter parses them: sections that cannot run off
 * the end, the one fixed linear memory, imports that are functions the host offers. The
 * caller says which functions the host offers.
 */
#include <string.h>

#include "wasm_check.h"

/* Reader over the module's bytes that cannot run off their end: past it everything reads as zero
 * and `failed` is set. */
typedef struct {
    const uint8_t *next;
    const uint8_t *end;
    bool           failed;
} wasm_reader_t;

static uint8_t read_byte(wasm_reader_t *reader)
{
    if (reader->next >= reader->end) {
        reader->failed = true;
        return 0;
    }
    return *reader->next++;
}

#define LEB_PAYLOAD_BITS  7
#define LEB_MORE_FLAG     0x80
#define LEB_U32_MAX_BYTES 5

static uint32_t read_leb_u32(wasm_reader_t *reader)
{
    uint32_t value = 0;
    for (int index = 0; index < LEB_U32_MAX_BYTES; index++) {
        uint8_t byte = read_byte(reader);
        value |= (uint32_t)(byte & ~LEB_MORE_FLAG) << (index * LEB_PAYLOAD_BITS);
        if ((byte & LEB_MORE_FLAG) == 0) {
            return value;
        }
    }
    reader->failed = true;
    return 0;
}

/* Length-prefixed name; NULL when it does not fit in what is left. */
static const uint8_t *read_name(wasm_reader_t *reader, uint32_t *length)
{
    *length = read_leb_u32(reader);
    if (reader->failed || *length > (size_t)(reader->end - reader->next)) {
        reader->failed = true;
        return NULL;
    }
    const uint8_t *name = reader->next;
    reader->next += *length;
    return name;
}

#define WASM_HEADER_BYTES            8
#define WASM_SECTION_CUSTOM          0
#define WASM_SECTION_IMPORT          2
#define WASM_SECTION_MEMORY          5
#define WASM_MEMORY_HAS_MAX          1
#define WASM_MEMORY_CUSTOM_PAGE      8
#define WASM_STANDARD_PAGE_LOG       16
#define WASM_LINEAR_MEMORY_MAX_BYTES 65536u
#define WASM_IMPORT_FUNCTION         0

/* wasm3 skips name subsections by adding their declared length to a pointer. The lengths are
 * checked before that can wrap on a 32-bit device. */
static bool check_custom_section(wasm_reader_t reader)
{
    static const char NAME_SECTION[] = "name";
    uint32_t          length;
    const uint8_t    *name = read_name(&reader, &length);
    if (reader.failed) {
        return false;
    }
    /* wasm3 compares the name as a C string, including an embedded NUL. */
    size_t name_length = sizeof NAME_SECTION - 1;
    if (length < name_length || memcmp(name, NAME_SECTION, name_length) != 0 ||
        (length > name_length && name[name_length] != 0)) {
        return true;
    }
    while (reader.next < reader.end) {
        read_byte(&reader); /* subsection type */
        uint32_t payload_length = read_leb_u32(&reader);
        if (reader.failed || payload_length > (size_t)(reader.end - reader.next)) {
            return false;
        }
        reader.next += payload_length;
    }
    return true;
}

/* The build and runtime accept the same fixed linear-memory declaration. Checked before the
 * interpreter can allocate or execute the module. */
static bool check_memory_section(wasm_reader_t reader)
{
    uint32_t count = read_leb_u32(&reader);
    if (count == 0) {
        return !reader.failed && reader.next == reader.end;
    }
    if (count != 1) {
        return false;
    }
    uint32_t flags = read_leb_u32(&reader);
    if ((flags & WASM_MEMORY_HAS_MAX) == 0 ||
        (flags & ~(WASM_MEMORY_HAS_MAX | WASM_MEMORY_CUSTOM_PAGE)) != 0) {
        return false;
    }
    uint32_t initial = read_leb_u32(&reader);
    uint32_t maximum = read_leb_u32(&reader);
    uint32_t page_log = (flags & WASM_MEMORY_CUSTOM_PAGE) != 0 ? read_leb_u32(&reader)
                                                               : WASM_STANDARD_PAGE_LOG;
    return !reader.failed && reader.next == reader.end && page_log <= WASM_STANDARD_PAGE_LOG &&
           initial == maximum && initial <= (WASM_LINEAR_MEMORY_MAX_BYTES >> page_log);
}

/* Whether the module's custom sections are bounded and everything it imports is a function of
 * the host API. The interpreter would load a module that imports anything else and fail only
 * when it is called. APP_OK, or APP_ERR_OTHER_API for a call of the host's own that this host
 * does not have (a module made for another version) and APP_ERR_BAD_MODULE for anything else. */
app_load_result_t wasm_check_module(const uint8_t *wasm, size_t wasm_size, unsigned grants,
                                    wasm_import_offered_fn is_offered)
{
    if (wasm_size < WASM_HEADER_BYTES) {
        return APP_ERR_BAD_MODULE;
    }
    wasm_reader_t reader = { wasm + WASM_HEADER_BYTES, wasm + wasm_size, false };
    while (reader.next < reader.end) {
        uint8_t  section = read_byte(&reader);
        uint32_t section_size = read_leb_u32(&reader);
        if (reader.failed || section_size > (size_t)(reader.end - reader.next)) {
            return APP_ERR_BAD_MODULE;
        }
        const uint8_t *section_end = reader.next + section_size;
        if (section == WASM_SECTION_CUSTOM &&
            !check_custom_section((wasm_reader_t){ reader.next, section_end, false })) {
            return APP_ERR_BAD_MODULE;
        }
        if (section == WASM_SECTION_MEMORY &&
            !check_memory_section((wasm_reader_t){ reader.next, section_end, false })) {
            return APP_ERR_BAD_MODULE;
        }
        if (section != WASM_SECTION_IMPORT) {
            reader.next += section_size;
            continue;
        }
        wasm_reader_t imports = { reader.next, section_end, false };
        uint32_t      import_count = read_leb_u32(&imports);
        for (uint32_t i = 0; i < import_count && !imports.failed; i++) {
            uint32_t       module_length, field_length;
            const uint8_t *module_name = read_name(&imports, &module_length);
            const uint8_t *field_name = read_name(&imports, &field_length);
            uint8_t        kind = read_byte(&imports);
            read_leb_u32(&imports); /* function type */
            if (imports.failed || kind != WASM_IMPORT_FUNCTION) {
                return APP_ERR_BAD_MODULE;
            }
            if (is_offered(module_name, module_length, field_name, field_length, grants)) {
                continue;
            }
            /* A call it did not ask for (the system API, writing files) is not a matter of
             * versions; neither is another module's function. */
            bool is_host_module = module_length == sizeof HOST_MODULE - 1 &&
                                  memcmp(module_name, HOST_MODULE, module_length) == 0;
            bool is_granted = is_offered(module_name, module_length, field_name, field_length,
                                         APP_GRANT_SYSTEM | APP_GRANT_FILES);
            return is_host_module && !is_granted ? APP_ERR_OTHER_API : APP_ERR_BAD_MODULE;
        }
        if (imports.failed || imports.next != section_end) {
            return APP_ERR_BAD_MODULE;
        }
        reader.next = section_end;
    }
    return APP_OK;
}
