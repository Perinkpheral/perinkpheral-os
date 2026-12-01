# What an application is, before and apart from running it: its manifest,
# its files on the device, the room it takes, the catalogs it comes from,
# the polls it asks for and the requests it waits in line with. Pure: it
# knows no interpreter, no screen and nothing of ESP-IDF.
idf_component_register(SRCS "certificate_file.c" "app_manifest.c" "app_manifest_settings.c" "app_manifest_hosts.c" "manifest_text.c" "app_store.c" "app_space.c" "catalog.c" "catalog_stream.c" "json_tree.c" "unicode.c"
                            "text_template.c" "poll_schedule.c" "poll_round.c" "poll_cooldown.c" "poll_memory.c" "poll_transport.c" "request_queue.c"
                            "app_update_policy.c" "app_update_schedule.c" "../../../sdk/lib/json_pick.c"
                       INCLUDE_DIRS "include" "../../../sdk/lib"
                       PRIV_INCLUDE_DIRS "../../../sdk"
                       REQUIRES board)
