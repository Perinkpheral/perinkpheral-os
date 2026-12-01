/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tinytest.h"

/* The store over a real folder, made fresh for every test. */

static char root[64];

static void fresh_root(void)
{
    strcpy(root, "/tmp/perinkpheral-store-XXXXXX");
    if (mkdtemp(root) == NULL) {
        perror("mkdtemp");
        exit(1);
    }
}

static void write_file(const char *folder, const char *file, const void *content, size_t size)
{
    char path[160];
    snprintf(path, sizeof path, "%s/%s", root, folder);
    mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/%s/%s", root, folder, file);
    FILE *out = fopen(path, "wb");
    fwrite(content, 1, size, out);
    fclose(out);
}

static void install(const char *folder, const char *name, const char *title)
{
    char manifest[160];
    snprintf(manifest, sizeof manifest, "{\"name\":\"%s\",\"title\":\"%s\",\"abi\":3}", name, title);
    write_file(folder, "manifest.json", manifest, strlen(manifest));
    write_file(folder, "app.wasm", "\0asm", 4);
}

static void test_list_is_sorted_by_title(void)
{
    fresh_root();
    install("plex", "plex", "Now Playing");
    install("clock", "clock", "Clock");
    install("hello", "hello", "Hello");

    app_manifest_t apps[8];
    CHECK(app_store_list(root, apps, 8) == 3);
    CHECK_STR(apps[0].name, "clock");
    CHECK_STR(apps[1].name, "hello");
    CHECK_STR(apps[2].name, "plex");
    CHECK_STR(apps[2].title, "Now Playing");
}

static void test_broken_ones_are_passed_over(void)
{
    fresh_root();
    install("good", "good", "Good");
    write_file("no-json", "manifest.json", "{oops", 5);
    write_file("no-manifest", "app.wasm", "\0asm", 4);
    /* a manifest that claims another application's name */
    install("impostor", "good", "Impostor");
    /* a stray file in the root is not an application */
    char stray_path[96];
    snprintf(stray_path, sizeof stray_path, "%s/README.txt", root);
    FILE *stray = fopen(stray_path, "w");
    fputs("not an application", stray);
    fclose(stray);

    app_manifest_t apps[8];
    CHECK(app_store_list(root, apps, 8) == 1);
    CHECK_STR(apps[0].name, "good");
}

static void test_capacity_and_missing_root(void)
{
    fresh_root();
    install("a", "a", "A");
    install("b", "b", "B");
    install("c", "c", "C");
    app_manifest_t apps[2];
    CHECK(app_store_list(root, apps, 2) == 2);

    CHECK(app_store_list("/nonexistent/perinkpheral", apps, 2) == 0);
}

static void test_read_module(void)
{
    fresh_root();
    install("hello", "hello", "Hello");
    size_t   size = 0;
    uint8_t *module = app_store_read_module(root, "hello", &size);
    CHECK(module != NULL && size == 4);
    CHECK(module != NULL && memcmp(module, "\0asm", 4) == 0);
    free(module);

    CHECK(app_store_read_module(root, "absent", &size) == NULL);

    write_file("empty", "app.wasm", "", 0);
    CHECK(app_store_read_module(root, "empty", &size) == NULL);

    static uint8_t too_large[APP_MODULE_MAX_BYTES + 1];
    write_file("huge", "app.wasm", too_large, sizeof too_large);
    CHECK(app_store_read_module(root, "huge", &size) == NULL);
    write_file("limit", "app.wasm", too_large, APP_MODULE_MAX_BYTES);
    module = app_store_read_module(root, "limit", &size);
    CHECK(module != NULL && size == APP_MODULE_MAX_BYTES);
    free(module);
}

static bool put_file(const char *name, const char *file, const char *content)
{
    char path[APP_STORE_PATH_MAX];
    if (!app_store_begin_file(root, name, file, path)) {
        return false;
    }
    FILE *incoming = fopen(path, "wb");
    if (incoming == NULL) {
        return false;
    }
    fwrite(content, 1, strlen(content), incoming);
    fclose(incoming);
    return app_store_commit_file(root, name, file);
}

static bool begin_file(const char *name, const char *file, const char *content)
{
    char path[APP_STORE_PATH_MAX];
    if (!app_store_begin_file(root, name, file, path)) {
        return false;
    }
    FILE *incoming = fopen(path, "wb");
    if (incoming == NULL) {
        return false;
    }
    fwrite(content, 1, strlen(content), incoming);
    fclose(incoming);
    return true;
}

static void leave_mark(const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s/.commit", root, name);
    fclose(fopen(path, "wb"));
}

static void test_several_files_at_once(void)
{
    fresh_root();
    /* all of them, as one step */
    CHECK(put_file("app", APP_FILE_MODULE, "old"));
    CHECK(begin_file("app", APP_FILE_MODULE, "new module"));
    CHECK(begin_file("app", "data.bin", "12345"));
    CHECK(app_store_file_size(root, "app", APP_FILE_MODULE) == 3); /* nothing yet */
    CHECK(app_store_commit_all(root, "app"));
    CHECK(app_store_file_size(root, "app", APP_FILE_MODULE) == 10);
    CHECK(app_store_file_size(root, "app", "data.bin") == 5);

    /* stopped half-way - the mark is there: the rest is put in place at start */
    CHECK(begin_file("app", APP_FILE_MODULE, "newer module!"));
    CHECK(begin_file("app", "data.bin", "1234567"));
    leave_mark("app");
    app_store_recover(root);
    CHECK(app_store_file_size(root, "app", APP_FILE_MODULE) == 13);
    CHECK(app_store_file_size(root, "app", "data.bin") == 7);

    /* a download that never finished - no mark: what it left goes, and what
     * was installed stays */
    CHECK(begin_file("app", APP_FILE_MODULE, "half"));
    app_store_recover(root);
    CHECK(app_store_file_size(root, "app", APP_FILE_MODULE) == 13);
    CHECK(app_store_commit_all(root, "app")); /* nothing was left to put in place */
    CHECK(app_store_file_size(root, "app", APP_FILE_MODULE) == 13);

    /* and before a new install, what a failed one left is dropped */
    CHECK(begin_file("app", "stale.bin", "x"));
    CHECK(app_store_drop_incoming(root, "app"));
    CHECK(app_store_commit_all(root, "app"));
    CHECK(app_store_file_size(root, "app", "stale.bin") < 0);
    CHECK(!app_store_commit_all(root, "../escape"));

    /* a first install that failed leaves no folder behind, dropped or found at start;
     * a folder that holds a file stays */
    char        folder[160];
    struct stat found;
    CHECK(begin_file("failed", APP_FILE_MODULE, "half"));
    CHECK(app_store_drop_incoming(root, "failed"));
    snprintf(folder, sizeof folder, "%s/failed", root);
    CHECK(stat(folder, &found) != 0);
    CHECK(begin_file("failed", APP_FILE_MODULE, "half"));
    app_store_recover(root);
    CHECK(stat(folder, &found) != 0);
    snprintf(folder, sizeof folder, "%s/app", root);
    CHECK(stat(folder, &found) == 0 && app_store_file_size(root, "app", APP_FILE_MODULE) == 13);
}

static void test_install_files(void)
{
    fresh_root();
    app_manifest_t apps[4];
    const char    *manifest = "{\"name\":\"fresh\",\"title\":\"Fresh\",\"version\":\"1\",\"abi\":3}";

    /* a new application: its folder is made, and it is listed once both files are in */
    CHECK(put_file("fresh", APP_FILE_MODULE, "first"));
    CHECK(app_store_list(root, apps, 4) == 0);
    CHECK(put_file("fresh", APP_FILE_MANIFEST, manifest));
    CHECK(app_store_list(root, apps, 4) == 1);

    /* a newer file takes the place of the one that was there */
    CHECK(put_file("fresh", APP_FILE_MODULE, "second!"));
    size_t   size = 0;
    uint8_t *module = app_store_read_module(root, "fresh", &size);
    CHECK(module != NULL && size == 7 && memcmp(module, "second!", 7) == 0);
    free(module);

    /* an upload that never finished leaves what was installed */
    char path[APP_STORE_PATH_MAX];
    CHECK(app_store_begin_file(root, "fresh", APP_FILE_MODULE, path));
    FILE *cut_short = fopen(path, "wb");
    fputs("hal", cut_short);
    fclose(cut_short);
    module = app_store_read_module(root, "fresh", &size);
    CHECK(module != NULL && size == 7);
    free(module);

    /* a name is not a path */
    CHECK(!app_store_begin_file(root, "../escape", APP_FILE_MODULE, path));
    CHECK(!app_store_begin_file(root, "", APP_FILE_MODULE, path));
    CHECK(!app_store_begin_file(root, "Capital", APP_FILE_MODULE, path));
    CHECK(!app_store_commit_file(root, "a/b", APP_FILE_MODULE));
    /* nothing was begun */
    CHECK(!app_store_commit_file(root, "absent", APP_FILE_MODULE));

    /* a data file beside them, read back in pieces */
    CHECK(put_file("fresh", "frames.bin", "0123456789"));
    char piece[8] = { 0 };
    CHECK(app_store_file_size(root, "fresh", "frames.bin") == 10);
    CHECK(app_store_read_file(root, "fresh", "frames.bin", 4, piece, 3) == 3 && piece[0] == '4');
    CHECK(app_store_read_file(root, "fresh", "frames.bin", 8, piece, 8) == 2);
    CHECK(app_store_read_file(root, "fresh", "frames.bin", 10, piece, 8) == 0);
    CHECK(app_store_file_size(root, "fresh", "absent.bin") < 0);
    CHECK(app_store_read_file(root, "fresh", "absent.bin", 0, piece, 8) < 0);
    CHECK(app_store_read_file(root, "fresh", "frames.bin", -1, piece, 8) < 0);
    /* a file's name is not a path either, and not an upload in progress */
    CHECK(!app_store_is_file_name("../frames.bin") && !app_store_is_file_name("a/b"));
    CHECK(!app_store_is_file_name(".hidden") && !app_store_is_file_name(""));
    CHECK(!app_store_is_file_name("Frames.bin") && !app_store_is_file_name("app.wasm.new"));
    CHECK(!app_store_is_file_name("012345678901234567890123"));
    CHECK(app_store_is_file_name("01234567890123456789012") && app_store_is_file_name("a"));
    CHECK(!app_store_begin_file(root, "fresh", "../x", path));
    CHECK(app_store_file_size(root, "fresh", "../fresh/frames.bin") < 0);
    CHECK(app_store_file_max_bytes("frames.bin") == APP_FILES_MAX_BYTES);

    CHECK(app_store_file_max_bytes(APP_FILE_MODULE) == APP_MODULE_MAX_BYTES);

    /* the application writes a file of its own: piece by piece, over a piece, no holes */
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 0, "abcd", 4) == APP_WRITE_OK);
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 4, "efgh", 4) == APP_WRITE_OK);
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 2, "XY", 2) == APP_WRITE_OK);
    CHECK(app_store_read_file(root, "fresh", "cache.bin", 0, piece, 8) == 8 &&
          memcmp(piece, "abXYefgh", 8) == 0);
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 9, "z", 1) == APP_WRITE_REFUSED);
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 1, "", 0) == APP_WRITE_REFUSED);
    /* not its module, not its manifest, not a path outside its folder */
    CHECK(app_store_write_file(root, "fresh", APP_FILE_MODULE, 0, "x", 1) == APP_WRITE_REFUSED);
    CHECK(app_store_write_file(root, "fresh", APP_FILE_MANIFEST, 0, "x", 1) == APP_WRITE_REFUSED);
    CHECK(app_store_write_file(root, "fresh", "../x", 0, "x", 1) == APP_WRITE_REFUSED);
    /* all its data files together have a share, counted as they lie on the
     * device - each a whole number of blocks: two small files are two blocks */
    static char big[APP_FILES_WRITER_MAX_BYTES];
    CHECK(app_store_write_file(root, "fresh", "big.bin", 0, big,
                               APP_FILES_WRITER_MAX_BYTES - 2 * MANIFEST_FILE_BLOCK_BYTES + 1) ==
          APP_WRITE_NO_SPACE);
    CHECK(app_store_write_file(root, "fresh", "big.bin", 0, big,
                               APP_FILES_WRITER_MAX_BYTES - 2 * MANIFEST_FILE_BLOCK_BYTES) == APP_WRITE_OK);
    CHECK(app_store_write_file(root, "fresh", "more.bin", 0, "i", 1) == APP_WRITE_NO_SPACE);
    /* a write inside a block the file already has needs no new space */
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 8, "i", 1) == APP_WRITE_OK);
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 0, "A", 1) == APP_WRITE_OK);
    /* length 0 at the start removes the file, and one that is not there is gone already */
    CHECK(app_store_write_file(root, "fresh", "big.bin", 0, "", 0) == APP_WRITE_OK);
    CHECK(app_store_file_size(root, "fresh", "big.bin") < 0);
    CHECK(app_store_write_file(root, "fresh", "big.bin", 0, "", 0) == APP_WRITE_OK);
    CHECK(app_store_write_file(root, "fresh", "cache.bin", 8, "i", 1) == APP_WRITE_OK);

    /* and off the device again: every file, the unfinished upload, the folder */
    CHECK(!app_store_remove(root, "../fresh") && !app_store_remove(root, "absent"));
    CHECK(app_store_remove(root, "fresh"));
    CHECK(app_store_list(root, apps, 4) == 0);
    CHECK(app_store_file_size(root, "fresh", "frames.bin") < 0);
    CHECK(!app_store_remove(root, "fresh"));
    CHECK(app_store_file_max_bytes(APP_FILE_MANIFEST) < APP_MODULE_MAX_BYTES);
}

static void test_package_files_are_not_written(void)
{
    fresh_root();
    static const char manifest[] = "{\"name\":\"certs\",\"title\":\"Certs\",\"abi\":3,\"writes_files\":true,"
                                   "\"certificates\":[\"root.pem\"]}";
    write_file("certs", APP_FILE_MANIFEST, manifest, strlen(manifest));
    write_file("certs", APP_FILE_MODULE, "\0asm", 4);
    write_file("certs", "root.pem", "-----", 5);
    /* what Perinkpheral OS reads as the package gave it: its translations, its authorities */
    CHECK(app_store_write_file(root, "certs", "manifest.ru", 0, "{", 1) == APP_WRITE_REFUSED);
    CHECK(app_store_write_file(root, "certs", "manifest.de", 0, "", 0) == APP_WRITE_REFUSED);
    CHECK(app_store_write_file(root, "certs", "root.pem", 0, "x", 1) == APP_WRITE_REFUSED);
    CHECK(app_store_write_file(root, "certs", "root.pem", 0, "", 0) == APP_WRITE_REFUSED);
    CHECK(app_store_file_size(root, "certs", "manifest.ru") < 0);
    CHECK(app_store_file_size(root, "certs", "root.pem") == 5);
    /* a file of its own, of any name else, is its own */
    CHECK(app_store_write_file(root, "certs", "other.pem", 0, "x", 1) == APP_WRITE_OK);
    CHECK(app_store_write_file(root, "certs", "manifest", 0, "x", 1) == APP_WRITE_OK);
    /* a manifest that cannot be read cannot say which are its certificates: no write */
    write_file("certs", APP_FILE_MANIFEST, "{oops", 5);
    CHECK(app_store_write_file(root, "certs", "root.pem", 0, "", 0) == APP_WRITE_FAILED);
    CHECK(app_store_write_file(root, "certs", "other.pem", 0, "y", 1) == APP_WRITE_FAILED);
    CHECK(app_store_file_size(root, "certs", "root.pem") == 5);
    char gone[APP_STORE_PATH_MAX];
    snprintf(gone, sizeof gone, "%s/certs/%s", root, APP_FILE_MANIFEST);
    CHECK(remove(gone) == 0);
    CHECK(app_store_write_file(root, "certs", "root.pem", 0, "", 0) == APP_WRITE_FAILED);
    CHECK(app_store_file_size(root, "certs", "root.pem") == 5);
}

static void test_retained_files_exceed_package_limit(void)
{
    fresh_root();
    install("app", "app", "App");
    static const char data[40 * 1024];
    write_file("app", "old.dat", data, sizeof data);
    write_file("app", "new.dat", data, sizeof data);
    long bytes = -1;
    CHECK(app_store_files_bytes(root, "app", &bytes) && bytes == 80 * 1024);
    CHECK(app_store_retained_bytes(root, "app", &bytes) && bytes == 80 * 1024);
    CHECK(app_store_remove(root, "app"));
    CHECK(rmdir(root) == 0);
}

static void test_translation_replacement(void)
{
    fresh_root();
    CHECK(put_file("app", "strings.ru", "old ids"));
    CHECK(put_file("app", "manifest.ru", "old title"));
    CHECK(put_file("app", "user.bin", "retained"));
    long retained_bytes;
    CHECK(app_store_retained_bytes(root, "app", &retained_bytes) &&
          retained_bytes == MANIFEST_FILE_BLOCK_BYTES);
    CHECK(begin_file("app", "app.wasm", "new module"));
    CHECK(begin_file("app", "strings.en", "new ids"));
    CHECK(begin_file("app", "manifest.json", "new manifest"));
    CHECK(app_store_commit_all(root, "app"));
    CHECK(app_store_file_size(root, "app", "strings.ru") < 0);
    CHECK(app_store_file_size(root, "app", "manifest.ru") < 0);
    CHECK(app_store_file_size(root, "app", "strings.en") == 7);
    CHECK(app_store_file_size(root, "app", "user.bin") == 8);
    CHECK(put_file("app", "manifest.ru", "another title"));
    CHECK(put_file("app", "app.wasm", "development module"));
    CHECK(app_store_file_size(root, "app", "strings.en") < 0);
    CHECK(app_store_file_size(root, "app", "manifest.ru") < 0);
    CHECK(app_store_file_size(root, "app", "user.bin") == 8);
    /* Recovery finishes deletion records and keeps already renamed tables. */
    CHECK(put_file("app", "strings.ru", "old"));
    CHECK(begin_file("app", "strings.ru", ""));
    CHECK(put_file("app", "strings.en", "new"));
    leave_mark("app");
    app_store_recover(root);
    CHECK(app_store_file_size(root, "app", "strings.ru") < 0);
    CHECK(app_store_file_size(root, "app", "strings.en") == 3);
}

int main(void)
{
    test_translation_replacement();
    test_retained_files_exceed_package_limit();
    test_list_is_sorted_by_title();
    test_broken_ones_are_passed_over();
    test_capacity_and_missing_root();
    test_read_module();
    test_install_files();
    test_several_files_at_once();
    test_package_files_are_not_written();
    REPORT();
}
