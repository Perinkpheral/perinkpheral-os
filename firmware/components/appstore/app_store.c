/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_store.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MANIFEST_FILE      "manifest.json"
#define MODULE_FILE        "app.wasm"
#define MANIFEST_MAX_BYTES (8 * 1024)
#define PATH_MAX_BYTES     APP_STORE_PATH_MAX
#define INCOMING_SUFFIX    ".new"
#define COMMIT_MARK        ".commit"
#define FOLDER_MODE        0755

/* The whole file plus a terminator, in memory the caller frees. NULL when it cannot be opened, is
 * empty, is larger than max_bytes, or there is no memory. */
static uint8_t *read_file(const char *path, size_t max_bytes, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    uint8_t *content = NULL;
    /* Every failure sets errno: ESP-IDF's malloc does not set it, and the scene loader uses it to
     * distinguish a lack of memory (fetched again soon) from a broken package. */
    errno = EIO;
    if (fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length <= 0 || (size_t)length > max_bytes) {
            errno = EFBIG;
        } else if (fseek(file, 0, SEEK_SET) == 0) {
            content = malloc((size_t)length + 1);
            if (content == NULL) {
                errno = ENOMEM;
            } else if (fread(content, 1, (size_t)length, file) != (size_t)length) {
                free(content);
                content = NULL;
                errno = EIO;
            }
            if (content != NULL) {
                content[length] = '\0';
                *size = (size_t)length;
            }
        }
    }
    /* Closing the file must not hide a memory refusal from the scene loader. */
    int read_errno = errno;
    if (fclose(file) != 0 && content != NULL) {
        free(content);
        content = NULL;
        read_errno = EIO;
    }
    errno = read_errno;
    return content;
}

static bool path_of(char *path, const char *root, const char *name, const char *file)
{
    int written = snprintf(path, PATH_MAX_BYTES, "%s/%s/%s", root, name, file);
    return written > 0 && written < PATH_MAX_BYTES;
}

bool app_store_is_ready(const char *root, const char *name)
{
    char        path[PATH_MAX_BYTES];
    struct stat found;
    if (!app_manifest_is_valid_name(name) || !path_of(path, root, name, COMMIT_MARK)) {
        return false;
    }
    return stat(path, &found) != 0 && errno == ENOENT;
}

static bool read_manifest(const char *root, const char *folder, app_manifest_t *manifest)
{
    char     path[PATH_MAX_BYTES];
    size_t   size;
    uint8_t *json = app_store_is_ready(root, folder) && path_of(path, root, folder, MANIFEST_FILE)
                        ? read_file(path, MANIFEST_MAX_BYTES, &size)
                        : NULL;
    if (json == NULL) {
        return false;
    }
    bool valid = app_manifest_parse((const char *)json, manifest) == APP_MANIFEST_OK &&
                 /* Otherwise two folders could claim one name and one set of settings. */
                 strcmp(manifest->name, folder) == 0;
    free(json);
    return valid;
}

static int by_title(const void *left, const void *right)
{
    return strcmp(((const app_manifest_t *)left)->title, ((const app_manifest_t *)right)->title);
}

int app_store_list(const char *root, app_manifest_t *manifests, int capacity)
{
    DIR *directory = opendir(root);
    if (directory == NULL) {
        return 0;
    }
    int            count = 0;
    struct dirent *entry;
    while (count < capacity && (entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] != '.' && read_manifest(root, entry->d_name, &manifests[count])) {
            count++;
        }
    }
    closedir(directory);
    app_store_sort_by_title(manifests, count);
    return count;
}

void app_store_sort_by_title(app_manifest_t *manifests, int count)
{
    qsort(manifests, (size_t)count, sizeof manifests[0], by_title);
}

uint8_t *app_store_read_module(const char *root, const char *name, size_t *size)
{
    char path[PATH_MAX_BYTES];
    return app_store_is_ready(root, name) && path_of(path, root, name, MODULE_FILE)
               ? read_file(path, APP_MODULE_MAX_BYTES, size)
               : NULL;
}

char *app_store_read_manifest(const char *root, const char *name)
{
    char   path[PATH_MAX_BYTES];
    size_t size;
    if (!app_store_is_ready(root, name) || !path_of(path, root, name, MANIFEST_FILE)) {
        return NULL;
    }
    return (char *)read_file(path, MANIFEST_MAX_BYTES, &size);
}

char *app_store_read_translation(const char *root, const char *name, const char *language)
{
    char   file[APP_FILE_NAME_MAX + 1];
    char   path[PATH_MAX_BYTES];
    size_t size;
    if (!app_store_is_ready(root, name) ||
        snprintf(file, sizeof file, "manifest.%s", language) >= (int)sizeof file ||
        !app_store_is_file_name(file) || !path_of(path, root, name, file)) {
        return NULL;
    }
    return (char *)read_file(path, MANIFEST_MAX_BYTES, &size);
}

bool app_store_is_file_name(const char *file)
{
    size_t length = strlen(file);
    if (length == 0 || length > APP_FILE_NAME_MAX || file[0] == '.') {
        return false;
    }
    for (const char *character = file; *character != '\0'; character++) {
        bool allowed = (*character >= 'a' && *character <= 'z') || (*character >= '0' && *character <= '9') ||
                       *character == '.' || *character == '-' || *character == '_';
        if (!allowed) {
            return false;
        }
    }
    /* The name of an upload in progress is not a file's. */
    return length < sizeof INCOMING_SUFFIX ||
           strcmp(file + length - (sizeof INCOMING_SUFFIX - 1), INCOMING_SUFFIX) != 0;
}

size_t app_store_file_max_bytes(const char *file)
{
    if (strcmp(file, APP_FILE_MANIFEST) == 0) {
        return MANIFEST_MAX_BYTES;
    }
    return strcmp(file, APP_FILE_MODULE) == 0 ? APP_MODULE_MAX_BYTES : APP_FILES_MAX_BYTES;
}

static bool file_path_of(char *path, const char *root, const char *name, const char *file, const char *suffix)
{
    if (!app_manifest_is_valid_name(name) || !app_store_is_file_name(file)) {
        return false;
    }
    int written = snprintf(path, PATH_MAX_BYTES, "%s/%s/%s%s", root, name, file, suffix);
    return written > 0 && written < PATH_MAX_BYTES;
}

bool app_store_begin_file(const char *root, const char *name, const char *file, char path[APP_STORE_PATH_MAX])
{
    char folder[PATH_MAX_BYTES];
    if (!file_path_of(path, root, name, file, INCOMING_SUFFIX) ||
        snprintf(folder, sizeof folder, "%s/%s", root, name) >= (int)sizeof folder) {
        return false;
    }
    struct stat found;
    return stat(folder, &found) == 0 || mkdir(folder, FOLDER_MODE) == 0;
}

#define COMMIT_ATTEMPTS 10
#define COMMIT_RETRY_US 20000

static bool replace_with(const char *incoming, const char *installed);

bool app_store_is_generated_translation(const char *file)
{
    const char *language = strncmp(file, "strings.", 8) == 0    ? file + 8
                           : strncmp(file, "manifest.", 9) == 0 ? file + 9
                                                                : "";
    return strlen(language) == 2 && language[0] >= 'a' && language[0] <= 'z' && language[1] >= 'a' &&
           language[1] <= 'z';
}

/* A development upload starts with the module, before any generated tables. */
bool app_store_prune_translations(const char *root, const char *name)
{
    char path[PATH_MAX_BYTES];
    if (!path_of(path, root, name, "")) {
        return false;
    }
    DIR *directory = opendir(path);
    if (directory == NULL) {
        return errno == ENOENT;
    }
    bool success = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            success = errno == 0;
            break;
        }
        if (app_store_is_generated_translation(entry->d_name)) {
            char file[PATH_MAX_BYTES];
            if (!file_path_of(file, root, name, entry->d_name, "") || remove(file) != 0) {
                success = false;
                break;
            }
        }
    }
    return closedir(directory) == 0 && success;
}

bool app_store_commit_file(const char *root, const char *name, const char *file)
{
    char incoming[PATH_MAX_BYTES], installed[PATH_MAX_BYTES];
    if (!file_path_of(incoming, root, name, file, INCOMING_SUFFIX) ||
        !file_path_of(installed, root, name, file, "")) {
        return false;
    }
    /* The file it replaces may be open at that moment (the poller reads a manifest for every
     * request), and an open file is not replaced. It is read briefly: retried a few times. */
    return (strcmp(file, MODULE_FILE) != 0 || app_store_prune_translations(root, name)) &&
           replace_with(incoming, installed);
}

/* An application is several files, and putting them in place one by one can stop half-way
 * (failure, power loss). A mark is left before the first and removed after the last. A folder
 * found with the mark at start has new files that were all present and checked, and the rest
 * are put in place then. Without the mark, new files are an unfinished download and are
 * removed. The mark's name is none a file may have. */

static bool is_incoming(const char *file)
{
    size_t length = strlen(file);
    return length > sizeof INCOMING_SUFFIX - 1 &&
           strcmp(file + length - (sizeof INCOMING_SUFFIX - 1), INCOMING_SUFFIX) == 0;
}

/* One new file, no more files, or an unreadable directory. */
static int find_incoming(const char *folder, char file[APP_STORE_PATH_MAX])
{
    DIR *directory = opendir(folder);
    if (directory == NULL) {
        return -1;
    }
    int found = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            found = errno == 0 ? 0 : -1;
            break;
        }
        if (is_incoming(entry->d_name) && strlen(entry->d_name) < APP_STORE_PATH_MAX) {
            strcpy(file, entry->d_name);
            found = 1;
            break;
        }
    }
    if (closedir(directory) != 0) {
        return -1;
    }
    return found;
}

static bool replace_with(const char *incoming, const char *installed)
{
    for (int attempt = 0; attempt < COMMIT_ATTEMPTS; attempt++) {
        if (rename(incoming, installed) == 0) {
            return true;
        }
        usleep(COMMIT_RETRY_US);
    }
    return false;
}

/* Every new file of the folder into its place, or, with `keeps` false, removed. */
static bool settle_incoming(const char *folder, bool keeps)
{
    char file[APP_STORE_PATH_MAX];
    int  found;
    while ((found = find_incoming(folder, file)) > 0) {
        char incoming[2 * PATH_MAX_BYTES], installed[2 * PATH_MAX_BYTES];
        snprintf(incoming, sizeof incoming, "%s/%s", folder, file);
        snprintf(installed, sizeof installed, "%s/%.*s", folder,
                 (int)(strlen(file) - (sizeof INCOMING_SUFFIX - 1)), file);
        const char *base = strrchr(installed, '/') + 1;
        struct stat found;
        bool deletes = keeps && app_store_is_generated_translation(base) && stat(incoming, &found) == 0 &&
                       found.st_size == 0;
        if (deletes && remove(installed) != 0 && errno != ENOENT) {
            return false;
        }
        if (!(keeps && !deletes ? replace_with(incoming, installed) : remove(incoming) == 0)) {
            return false;
        }
    }
    return found == 0;
}

static bool folder_of(char folder[PATH_MAX_BYTES], char mark[PATH_MAX_BYTES + sizeof COMMIT_MARK],
                      const char *root, const char *name)
{
    if (!app_manifest_is_valid_name(name) ||
        snprintf(folder, PATH_MAX_BYTES, "%s/%s", root, name) >= PATH_MAX_BYTES) {
        return false;
    }
    snprintf(mark, PATH_MAX_BYTES + sizeof COMMIT_MARK, "%s/%s", folder, COMMIT_MARK);
    return true;
}

/* Empty incoming tables are deletion records. They survive an interrupted commit, so recovery never
 * mistakes an already installed new table for an obsolete one. */
static bool stage_translation_removals(const char *folder)
{
    DIR *directory = opendir(folder);
    if (directory == NULL) {
        return false;
    }
    bool success = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            success = errno == 0;
            break;
        }
        if (!app_store_is_generated_translation(entry->d_name)) {
            continue;
        }
        char incoming[2 * PATH_MAX_BYTES];
        snprintf(incoming, sizeof incoming, "%s/%.*s%s", folder, APP_FILE_NAME_MAX, entry->d_name,
                 INCOMING_SUFFIX);
        struct stat found;
        if (stat(incoming, &found) == 0) {
            continue;
        }
        if (errno != ENOENT) {
            success = false;
            break;
        }
        FILE *record = fopen(incoming, "wb");
        if (record == NULL || fclose(record) != 0) {
            success = false;
            break;
        }
    }
    return closedir(directory) == 0 && success;
}

bool app_store_commit_all(const char *root, const char *name)
{
    char folder[PATH_MAX_BYTES], mark[PATH_MAX_BYTES + sizeof COMMIT_MARK];
    if (!folder_of(folder, mark, root, name)) {
        return false;
    }
    char        manifest[PATH_MAX_BYTES];
    struct stat found;
    if (!file_path_of(manifest, root, name, MANIFEST_FILE, INCOMING_SUFFIX)) {
        return false;
    }
    if (stat(manifest, &found) == 0 && !stage_translation_removals(folder)) {
        return false;
    }
    FILE *marked = fopen(mark, "wb");
    if (marked == NULL || fclose(marked) != 0) {
        return false;
    }
    /* Half-way and failed, the mark stays: the rest is done at the next start. */
    return settle_incoming(folder, true) && remove(mark) == 0;
}

bool app_store_drop_incoming(const char *root, const char *name)
{
    char folder[PATH_MAX_BYTES], mark[PATH_MAX_BYTES + sizeof COMMIT_MARK];
    if (!folder_of(folder, mark, root, name)) {
        return false;
    }
    /* A commit cut short is finished first: its files were checked, and the mark says so. Left in
     * place, the mark would vouch at the next start for whatever this install leaves half-written. */
    struct stat found;
    if (stat(mark, &found) == 0) {
        return settle_incoming(folder, true) && remove(mark) == 0;
    }
    if (errno != ENOENT) {
        return false;
    }
    /* A first install has no folder yet. */
    if (stat(folder, &found) != 0) {
        return errno == ENOENT;
    }
    if (!settle_incoming(folder, false)) {
        return false;
    }
    /* An empty folder left by a failed first install belongs to no application; rmdir() leaves a
     * folder with a file in it. */
    rmdir(folder);
    return true;
}

void app_store_recover(const char *root)
{
    DIR *directory = opendir(root);
    if (directory == NULL) {
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        char folder[PATH_MAX_BYTES], mark[PATH_MAX_BYTES + sizeof COMMIT_MARK];
        if (!folder_of(folder, mark, root, entry->d_name)) {
            continue;
        }
        struct stat found;
        bool        was_commit_interrupted = stat(mark, &found) == 0;
        if (!was_commit_interrupted && errno != ENOENT) {
            continue;
        }
        if (settle_incoming(folder, was_commit_interrupted) &&
            (!was_commit_interrupted || remove(mark) == 0)) {
            rmdir(folder); /* only an empty one goes: a first install that failed */
        }
    }
    closedir(directory);
}

long app_store_file_size(const char *root, const char *name, const char *file)
{
    char        path[PATH_MAX_BYTES];
    struct stat found;
    if (!file_path_of(path, root, name, file, "")) {
        return APP_FILE_FAILED;
    }
    if (stat(path, &found) != 0) {
        return errno == ENOENT ? APP_FILE_NOT_FOUND : APP_FILE_FAILED;
    }
    return S_ISREG(found.st_mode) ? (long)found.st_size : APP_FILE_FAILED;
}

long app_store_read_file(const char *root, const char *name, const char *file, long offset, void *bytes,
                         size_t capacity)
{
    char path[PATH_MAX_BYTES];
    if (offset < 0 || !file_path_of(path, root, name, file, "")) {
        return APP_FILE_FAILED;
    }
    FILE *opened = fopen(path, "rb");
    if (opened == NULL) {
        return errno == ENOENT ? APP_FILE_NOT_FOUND : APP_FILE_FAILED;
    }
    long count = APP_FILE_FAILED;
    if (fseek(opened, offset, SEEK_SET) == 0) {
        count = (long)fread(bytes, 1, capacity, opened);
        if (ferror(opened)) {
            count = APP_FILE_FAILED;
        }
    }
    return fclose(opened) == 0 ? count : APP_FILE_FAILED;
}

static bool is_data_file(const char *file)
{
    size_t length = strlen(file);
    bool   is_incoming = length >= sizeof INCOMING_SUFFIX &&
                         strcmp(file + length - (sizeof INCOMING_SUFFIX - 1), INCOMING_SUFFIX) == 0;
    return strcmp(file, APP_FILE_MANIFEST) != 0 && strcmp(file, APP_FILE_MODULE) != 0 && !is_incoming;
}

/* Files Perinkpheral OS reads as the package gave them: the manifest, its translations, the
 * certificate authorities the page showed before installing. Not the application's to
 * rewrite: APP_WRITE_REFUSED. A manifest that cannot be read or parsed, if only for memory,
 * cannot name its certificates: APP_WRITE_FAILED. */
static app_write_result_t package_file_check(const char *root, const char *name, const char *file)
{
    if (strncmp(file, "manifest.", sizeof "manifest." - 1) == 0) {
        return APP_WRITE_REFUSED;
    }
    char *manifest = app_store_read_manifest(root, name);
    if (manifest == NULL) {
        return APP_WRITE_FAILED;
    }
    char certificates[MANIFEST_CERTIFICATES_MAX][MANIFEST_FILE_NAME_MAX + 1];
    int  count = app_manifest_certificates(manifest, certificates, MANIFEST_CERTIFICATES_MAX);
    free(manifest);
    if (count < 0) {
        return APP_WRITE_FAILED;
    }
    for (int i = 0; i < count; i++) {
        if (strcmp(certificates[i], file) == 0) {
            return APP_WRITE_REFUSED;
        }
    }
    return APP_WRITE_OK;
}

/* What a file of so many bytes takes of the partition: whole blocks. Rounded without forming
 * size + block, so any size up to LONG_MAX - (block - 1) stays representable. */
static long taken_by(long size)
{
    return size <= 0 ? 0 : ((size - 1) / MANIFEST_FILE_BLOCK_BYTES + 1) * MANIFEST_FILE_BLOCK_BYTES;
}

/* An incomplete census cannot authorize a write against a quota. */
static bool data_bytes(const char *root, const char *name, const char *except, bool with_translations,
                       long *bytes)
{
    char folder[PATH_MAX_BYTES];
    if (snprintf(folder, sizeof folder, "%s/%s", root, name) >= (int)sizeof folder) {
        return false;
    }
    DIR *directory = opendir(folder);
    if (directory == NULL) {
        return false;
    }
    long total = 0;
    bool complete = false;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            complete = errno == 0;
            break;
        }
        if ((!with_translations && app_store_is_generated_translation(entry->d_name)) ||
            entry->d_name[0] == '.' || !is_data_file(entry->d_name) || strcmp(entry->d_name, except) == 0) {
            continue;
        }
        long size = app_store_file_size(root, name, entry->d_name);
        if (size < 0 || size > LONG_MAX - (MANIFEST_FILE_BLOCK_BYTES - 1) ||
            total > LONG_MAX - taken_by(size)) {
            break;
        }
        total += taken_by(size);
    }
    if (closedir(directory) != 0) {
        complete = false;
    }
    if (complete) {
        *bytes = total;
    }
    return complete;
}

bool app_store_files_bytes(const char *root, const char *name, long *bytes)
{
    return data_bytes(root, name, "", true, bytes);
}

bool app_store_retained_bytes(const char *root, const char *name, long *bytes)
{
    return data_bytes(root, name, "", false, bytes);
}

app_write_result_t app_store_write_file(const char *root, const char *name, const char *file, long offset,
                                        const void *bytes, size_t length)
{
    char path[PATH_MAX_BYTES];
    if (offset < 0 || !is_data_file(file) || !file_path_of(path, root, name, file, "")) {
        return APP_WRITE_REFUSED;
    }
    app_write_result_t package = package_file_check(root, name, file);
    if (package != APP_WRITE_OK) {
        return package;
    }
    long size = app_store_file_size(root, name, file);
    if (size == APP_FILE_FAILED) {
        return APP_WRITE_FAILED;
    }
    if (length == 0) {
        if (offset != 0) {
            return APP_WRITE_REFUSED;
        }
        return size < 0 || remove(path) == 0 ? APP_WRITE_OK : APP_WRITE_FAILED;
    }
    long size_before = size > 0 ? size : 0;
    if (offset > size_before) {
        return APP_WRITE_REFUSED; /* a file has no holes */
    }
    long end = offset + (long)length;
    long size_after = end > size_before ? end : size_before;
    long other_bytes;
    if (!data_bytes(root, name, file, true, &other_bytes)) {
        return APP_WRITE_FAILED;
    }
    if (size_after > APP_FILES_WRITER_MAX_BYTES ||
        other_bytes > APP_FILES_WRITER_MAX_BYTES - taken_by(size_after)) {
        return APP_WRITE_NO_SPACE;
    }
    FILE *opened = fopen(path, size < 0 ? "wb" : "r+b");
    if (opened == NULL) {
        return APP_WRITE_FAILED;
    }
    bool written = fseek(opened, offset, SEEK_SET) == 0 && fwrite(bytes, 1, length, opened) == length;
    return fclose(opened) == 0 && written ? APP_WRITE_OK : APP_WRITE_FAILED;
}

bool app_store_remove(const char *root, const char *name)
{
    char folder[PATH_MAX_BYTES];
    if (!app_manifest_is_valid_name(name) ||
        snprintf(folder, sizeof folder, "%s/%s", root, name) >= (int)sizeof folder) {
        return false;
    }
    DIR *directory = opendir(folder);
    if (directory == NULL) {
        return false;
    }
    bool           emptied = true;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char path[PATH_MAX_BYTES + sizeof entry->d_name + 1];
        snprintf(path, sizeof path, "%s/%s", folder, entry->d_name);
        emptied = remove(path) == 0 && emptied;
    }
    closedir(directory);
    return emptied && rmdir(folder) == 0;
}
