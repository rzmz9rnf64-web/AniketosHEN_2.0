/* AniketosHEN is a derivative distribution of OnionHEN
 * (https://github.com/aydencharles/onionHEN, Copyright (C) OnionHEN /
 * LightningMods, GPL-3.0-or-later).
 */
#pragma once

/* ApexHEN: an independent fork. Display name is ApexHEN; on-disk folders keep
 * the AniketosHEN_2.0 names so existing installs and configs migrate with no
 * copy step. */
#define APEXHEN_DIST_NAME "ApexHEN"
#define APEXHEN_VERSION "0.1.0-dev"
#define APEXHEN_BASE "AniketosHEN 2.1.3"
#define ANIKETOS_DIST_NAME "AniketosHEN"
#define ANIKETOS_DIST_DIR_NAME "AniketosHEN_2.0"

#define ANIKETOS_DIST_LEGACY_NAME "OnionHEN"
#define ANIKETOS_DIST_LEGACY_DIR_NAME "OnionHEN"
#define ANIKETOS_DIST_UPSTREAM_URL "https://github.com/aydencharles/onionHEN"

#ifndef ANIKETOS_DIST_ISSUES_URL
#define ANIKETOS_DIST_ISSUES_URL "the " ANIKETOS_DIST_NAME " issue tracker"
#endif

#define ANIKETOS_DIST_DATA_ROOT "/data/" ANIKETOS_DIST_DIR_NAME
#define ANIKETOS_DIST_USER_DATA_ROOT "/user/data/" ANIKETOS_DIST_DIR_NAME

#define ANIKETOS_DIST_LEGACY_DATA_ROOT "/data/" ANIKETOS_DIST_LEGACY_DIR_NAME
#define ANIKETOS_DIST_LEGACY_USER_DATA_ROOT                                       \
  "/user/data/" ANIKETOS_DIST_LEGACY_DIR_NAME

#define ANIKETOS_DIST_CONFIG_NAME "config.ini"
#define ANIKETOS_DIST_CONFIG_PATH ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_CONFIG_NAME
#define ANIKETOS_DIST_USER_CONFIG_PATH                                            \
  ANIKETOS_DIST_USER_DATA_ROOT "/" ANIKETOS_DIST_CONFIG_NAME
#define ANIKETOS_DIST_LEGACY_CONFIG_PATH                                          \
  ANIKETOS_DIST_LEGACY_DATA_ROOT "/" ANIKETOS_DIST_CONFIG_NAME
#define ANIKETOS_DIST_LEGACY_USER_CONFIG_PATH                                     \
  ANIKETOS_DIST_LEGACY_USER_DATA_ROOT "/" ANIKETOS_DIST_CONFIG_NAME

#define ANIKETOS_DIST_LOG_PATH ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_NAME ".log"
#define ANIKETOS_DIST_CRASH_LOG_PATH                                              \
  ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_NAME "_crash.log"
#define ANIKETOS_DIST_UTIL_LOG_PATH                                               \
  ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_NAME "_util_daemon.log"
#define ANIKETOS_DIST_UTIL_CRASH_LOG_PATH                                         \
  ANIKETOS_DIST_DATA_ROOT "/" ANIKETOS_DIST_NAME "_util_crash.log"
#define ANIKETOS_DIST_SHELLUI_LOG_PATH                                            \
  ANIKETOS_DIST_USER_DATA_ROOT "/" ANIKETOS_DIST_NAME "_shellui.log"

#define ANIKETOS_DIST_JS_PENDING_PATH ANIKETOS_DIST_USER_DATA_ROOT "/js_inject_pending"
#define ANIKETOS_DIST_JS_UNCONFIRMED_PATH                                         \
  ANIKETOS_DIST_USER_DATA_ROOT "/js_inject_unconfirmed"

#define ANIKETOS_DIST_MIGRATION_MARKER ".migrated_from_" ANIKETOS_DIST_LEGACY_NAME
#define ANIKETOS_DIST_MIGRATION_LOG "migration.log"
