/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* The host's own words in the device language: its notices, questions and the names of days and
 * months. English is always present; another language is a table of the same words, and a
 * missing word falls back to English. Pure. */
typedef enum {
    /* what the buttons do */
    WORD_DISMISS,
    WORD_CANCEL,
    WORD_CLOSE,
    WORD_FORMAT,
    WORD_SKIP,
    WORD_SAVE,
    WORD_NEXT,
    WORD_BACK,
    /* notices of the host: a line, or two that are read together */
    WORD_STORAGE,
    WORD_STORAGE_ERROR,
    WORD_UPDATING,
    WORD_UPDATING_IN_PROGRESS,
    WORD_CANNOT_START,
    WORD_CRASHED,
    WORD_FILE_NOT_FOUND,
    WORD_OUT_OF_MEMORY,
    WORD_UPDATE_THE_APP,
    WORD_UPDATE_THE_FIRMWARE,
    WORD_INVALID_APP,
    /* questions confirmed only at the device */
    WORD_UPDATE,
    WORD_UPDATE_FIRMWARE,
    WORD_FACTORY,
    WORD_FACTORY_RESET,
    WORD_RESET,
    WORD_JOIN,
    WORD_FORGET,
    WORD_FORGET_NETWORK,
    WORD_INSTALL,
    WORD_INSTALL_SYSTEM_APP,
    /* why an application has nothing to show */
    WORD_LOADING,
    WORD_NOT_SET_UP,
    WORD_OPEN_THE_PAGE,
    WORD_NO_NETWORK,
    WORD_NO_ANSWER,
    WORD_NOT_ALLOWED,
    WORD_NOT_TRUSTED,
    WORD_CHECK_THE_CERTIFICATE,
    WORD_TOO_LARGE,
    WORD_NO_MEMORY,
    WORD_ACCESS_DENIED,
    WORD_CHECK_THE_SETTINGS,
    WORD_NOT_FOUND,
    WORD_CHECK_THE_ADDRESS,
    WORD_CODE,
    /* time */
    WORD_TODAY,
    WORD_TOMORROW,
    WORD_SUNDAY,                  /* and the six after it */
    WORD_SUN = WORD_SUNDAY + 7,   /* the same, short */
    WORD_JANUARY = WORD_SUN + 7,  /* as in "13 November", and the eleven after it */
    WORD_JAN = WORD_JANUARY + 12, /* short */
    WORD_CHECKING = WORD_JAN + 12,
    WORD_STARTING,
    WORD_FIRMWARE,
    WORD_KEEP_DEVICE_ON,
    WORD_EXIT_RECOVERY,
    WORD_UPDATE_FAILED,
    WORD_JOIN_WIFI,
    WORD_FIRMWARE_TITLE,
    WORD_OPEN,
    WORD_DEVICE_PAGE,
    WORD_UPDATE_CANCELLED,
    WORD_PREPARING,
    WORD_UPDATE_PREPARATION,
    WORD_RECOVERY,
    WORD_CONNECTING,
    WORD_TO_WIFI,
    WORD_DECIMAL_POINT,
    WORD_APP_MEMORY_UNAVAILABLE,
    /* the start after the battery ran empty */
    WORD_BATTERY,
    WORD_DISCHARGED,
    WORD_COUNT,
} word_t;

/* The language by its code ("en", "ru"); a language without host words is English. */
void words_use(const char *language);

const char *word(word_t id);

#ifdef __cplusplus
}
#endif
