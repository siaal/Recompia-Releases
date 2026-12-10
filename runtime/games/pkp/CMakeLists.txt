# SPDX-License-Identifier: GPL-3.0-or-later
# The game module (docs/GAME_BOUNDARY.md, pkp_game.h). Libraries, each a superset of the one before:
#   nxrt_game_pkp_data   identity, branding, factory controls.ini, the [pkp] key table (pure data)
#   nxrt_game_pkp_core   + title facts, test probes (links nxrt)
#   nxrt_game_pkp        + play-mode hooks (links nxrt_gfx; only with NXRT_BUILD_GFX). pkp.exe links this one.
set(_pkp "${CMAKE_CURRENT_SOURCE_DIR}")
set(_rt "${PROJECT_SOURCE_DIR}")
# The hook sites the lift was made from, as a short hash (line endings folded) in the co-op rules (pkp_coop.h kCoopRules): a build lifted
# from other sites is refused at the co-op join. Read at configure time only: main.sites is not made a configure dependency, because
# NxRecomp.cmake already declares it in builds that move the guest layout (Android), and ninja refuses one file declared twice under
# two spellings (a stale lift is caught by pkp_lift_check).
set(_pkp_sites "${_rt}/../recomp/games/pkp/main.sites")
if(EXISTS "${_pkp_sites}")
    file(READ "${_pkp_sites}" _pkp_sites_text)
    string(REPLACE "\r\n" "\n" _pkp_sites_text "${_pkp_sites_text}")
    string(SHA256 _pkp_sites_hash "${_pkp_sites_text}")
    string(SUBSTRING "${_pkp_sites_hash}" 0 12 _pkp_sites_hash)
else()
    set(_pkp_sites_hash "nosites")
endif()
message(STATUS "pkp: main.sites hash ${_pkp_sites_hash}")
add_compile_definitions(PKP_SITES_HASH="${_pkp_sites_hash}")
set(NXRT_GAME_PKP_INCLUDES "${_rt}/include" "${_rt}/games" "${_pkp}" "${_rt}/src/gfx" "${_rt}/src/gfx/play")
if(NXRT_TESTTOOLS OR NXRT_TEST_SCRIPTS)
    list(APPEND NXRT_GAME_PKP_INCLUDES "${_rt}/src/testtools")   # test/pkp_tt_probe.cpp
endif()

add_library(nxrt_game_pkp_data STATIC
    "${_pkp}/core/pkp_data.cpp"
    "${_pkp}/core/pkp_settings_table.cpp")
target_include_directories(nxrt_game_pkp_data PUBLIC ${NXRT_GAME_PKP_INCLUDES})
# release builds: every gameplay mod switch of the [pkp] table defaults on unless opt_in, or the table does not compile (pkp_settings_table.cpp)
option(PKP_GAMEPLAY_DEFAULTS_CHECK "refuse a [pkp] gameplay mod that defaults off (game-build sets it with PKP_RELEASE)" OFF)
target_compile_definitions(nxrt_game_pkp_data PRIVATE PKP_GAMEPLAY_DEFAULTS_CHECK=$<BOOL:${PKP_GAMEPLAY_DEFAULTS_CHECK}>)
target_compile_features(nxrt_game_pkp_data PUBLIC cxx_std_20)

add_library(nxrt_game_pkp_core STATIC "${_pkp}/core/pkp_core.cpp")
if(NXRT_TESTTOOLS OR NXRT_TEST_SCRIPTS)
    # the test tooling's read-only state probes (registered in pkp_core.cpp); release packages build them for scripted runs (the
    # optimized build's play-test waits until the player is in the world and outdoors)
    target_sources(nxrt_game_pkp_core PRIVATE "${_pkp}/test/pkp_tt_probe.cpp")
endif()
target_link_libraries(nxrt_game_pkp_core PUBLIC nxrt_game_pkp_data nxrt)

if(TARGET nxrt_gfx)
    add_library(nxrt_game_pkp STATIC
        # core
        "${_pkp}/core/pkp_coop.cpp"
        "${_pkp}/core/pkp_coop_bag.cpp"
        "${_pkp}/core/pkp_coop_bags.cpp"
        "${_pkp}/core/pkp_coop_bags_store.cpp"
        "${_pkp}/core/pkp_coop_bags_credit.cpp"
        "${_pkp}/core/pkp_coop_catchup.cpp"
        "${_pkp}/core/pkp_coop_census.cpp"
        "${_pkp}/core/pkp_coop_curtain.cpp"
        "${_pkp}/core/pkp_coop_events.cpp"
        "${_pkp}/core/pkp_coop_join.cpp"
        "${_pkp}/core/pkp_coop_link.cpp"
        "${_pkp}/core/pkp_coop_parts.cpp"
        "${_pkp}/core/pkp_coop_lease.cpp"
        "${_pkp}/core/pkp_coop_linkhealth.cpp"
        "${_pkp}/core/pkp_coop_lease_beat.cpp"
        "${_pkp}/core/pkp_coop_lease_ask.cpp"
        "${_pkp}/core/pkp_coop_refuse.cpp"
        "${_pkp}/core/pkp_coop_lock.cpp"
        "${_pkp}/core/pkp_coop_notice.cpp"
        "${_pkp}/core/pkp_coop_outcomes.cpp"
        "${_pkp}/core/pkp_coop_recipes.cpp"
        "${_pkp}/core/pkp_coop_discovery.cpp"
        "${_pkp}/core/pkp_coop_unlocks.cpp"
        "${_pkp}/core/pkp_coop_tutorials.cpp"
        "${_pkp}/core/pkp_coop_hints.cpp"
        "${_pkp}/core/pkp_coop_purchases.cpp"
        "${_pkp}/core/pkp_coop_purchase_world.cpp"
        "${_pkp}/core/pkp_coop_purchase_repair.cpp"
        "${_pkp}/core/pkp_coop_stock.cpp"
        "${_pkp}/core/pkp_coop_shop_rows.cpp"
        "${_pkp}/core/pkp_coop_pclock.cpp"
        "${_pkp}/core/pkp_coop_money.cpp"
        "${_pkp}/core/pkp_coop_requests.cpp"
        "${_pkp}/core/pkp_coop_mud.cpp"
        "${_pkp}/core/pkp_coop_session.cpp"
        "${_pkp}/core/pkp_coop_story.cpp"
        "${_pkp}/core/pkp_coop_story_catchup.cpp"
        "${_pkp}/core/pkp_coop_story_steps.cpp"
        "${_pkp}/core/pkp_coop_memberhold.cpp"
        "${_pkp}/core/pkp_coop_claims.cpp"
        "${_pkp}/core/pkp_coop_claims_grant.cpp"
        "${_pkp}/core/pkp_coop_claims_end.cpp"
        "${_pkp}/core/pkp_coop_quests.cpp"
        "${_pkp}/core/pkp_coop_talk.cpp"
        "${_pkp}/core/pkp_coop_gimmicks.cpp"
        "${_pkp}/core/pkp_coop_trace.cpp"
        "${_pkp}/core/pkp_coop_held.cpp"
        "${_pkp}/core/pkp_coop_linkqueue.cpp"
        "${_pkp}/core/pkp_coop_placement.cpp"
        "${_pkp}/core/pkp_coop_contents.cpp"
        "${_pkp}/core/pkp_coop_fadeout.cpp"
        "${_pkp}/core/pkp_coop_scenes.cpp"
        "${_pkp}/core/pkp_coop_charown.cpp"
        "${_pkp}/core/pkp_coop_containers.cpp"
        "${_pkp}/core/pkp_coop_stores.cpp"
        "${_pkp}/core/pkp_coop_travel.cpp"
        "${_pkp}/core/pkp_coop_vote.cpp"
        "${_pkp}/core/pkp_coop_polls.cpp"
        "${_pkp}/core/pkp_coop_minigame.cpp"
        "${_pkp}/core/pkp_coop_wirelog.cpp"
        "${_pkp}/core/pkp_coop_digest.cpp"
        "${_pkp}/core/pkp_coop_fields.cpp"
        "${_pkp}/core/pkp_coop_records.cpp"
        "${_pkp}/core/pkp_coop_levels.cpp"
        "${_pkp}/core/pkp_coop_abilities.cpp"
        "${_pkp}/core/pkp_coop_story_flags.cpp"
        "${_pkp}/core/pkp_coop_group.cpp"
        "${_pkp}/core/pkp_coop_groupfile.cpp"
        "${_pkp}/core/pkp_coop_skits.cpp"
        "${_pkp}/core/pkp_coop_content_state.cpp"
        "${_pkp}/core/pkp_coop_orders.cpp"
        "${_pkp}/core/pkp_coop_role.cpp"
        "${_pkp}/core/pkp_coop_party.cpp"
        "${_pkp}/core/pkp_coop_party_answers.cpp"
        "${_pkp}/core/pkp_coop_party_check.cpp"
        "${_pkp}/core/pkp_coop_party_bags.cpp"
        "${_pkp}/core/pkp_coop_party_self.cpp"
        "${_pkp}/core/pkp_coop_jobs.cpp"
        "${_pkp}/core/pkp_coop_friendship.cpp"
        "${_pkp}/core/pkp_coop_feed.cpp"
        "${_pkp}/core/pkp_coop_posters.cpp"
        "${_pkp}/core/pkp_coop_gives.cpp"
        "${_pkp}/core/pkp_coop_ground.cpp"
        "${_pkp}/core/pkp_coop_acting.cpp"
        "${_pkp}/core/pkp_coop_actor.cpp"
        "${_pkp}/core/pkp_coop_actor_ledger.cpp"
        "${_pkp}/core/pkp_coop_owner.cpp"
        "${_pkp}/core/pkp_coop_newcomer.cpp"
        "${_pkp}/core/pkp_coop_intents.cpp"
        "${_pkp}/core/pkp_coop_intents_kinds.cpp"
        "${_pkp}/core/pkp_coop_doors.cpp"
        "${_pkp}/core/pkp_coop_title.cpp"
        "${_pkp}/core/pkp_coop_takeout.cpp"
        "${_pkp}/core/pkp_coop_savenow.cpp"
        "${_pkp}/core/pkp_coop_deposit.cpp"
        "${_pkp}/core/pkp_coop_buildstart.cpp"
        "${_pkp}/core/pkp_coop_builddone.cpp"
        "${_pkp}/core/pkp_coop_worldaction.cpp"
        "${_pkp}/core/pkp_coop_caps.cpp"
        "${_pkp}/core/pkp_coop_confirmtalk.cpp"
        "${_pkp}/core/pkp_coop_repairs.cpp"
        "${_pkp}/core/pkp_coop_reconcile.cpp"
        "${_pkp}/core/pkp_coop_follow.cpp"
        "${_pkp}/core/pkp_coop_follow_asks.cpp"
        "${_pkp}/core/pkp_coop_follow_leave.cpp"
        "${_pkp}/core/pkp_coop_follow_owner.cpp"
        "${_pkp}/core/pkp_coop_carry.cpp"
        "${_pkp}/core/pkp_coop_offer.cpp"
        "${_pkp}/core/pkp_coop_escort_marks.cpp"
        # the one shared save
        "${_pkp}/core/pkp_coop_saveset.cpp"
        "${_pkp}/core/pkp_coop_savecopy.cpp"
        "${_pkp}/core/pkp_coop_talkrec.cpp"
        "${_pkp}/core/pkp_coop_warp.cpp"
        "${_pkp}/core/pkp_coop_stage.cpp"
        "${_pkp}/core/pkp_coop_drop.cpp"
        "${_pkp}/core/pkp_coop_entry.cpp"
        "${_pkp}/core/pkp_coop_epoch.cpp"
        "${_pkp}/core/pkp_coop_quality.cpp"
        "${_pkp}/core/pkp_coop_cutoff.cpp"
        "${_pkp}/core/pkp_coop_flight.cpp"
        "${_pkp}/core/pkp_coop_hooks_census.cpp"
        "${_pkp}/core/pkp_coop_oob.cpp"
        "${_pkp}/core/pkp_coop_effects.cpp"
        "${_pkp}/core/pkp_coop_effects_apply.cpp"
        "${_pkp}/core/pkp_journal.cpp"
        "${_pkp}/core/pkp_journal_feature.cpp"
        "${_pkp}/core/pkp_journal_actor.cpp"
        "${_pkp}/core/pkp_journal_events.cpp"
        "${_pkp}/core/pkp_journal_talk.cpp"
        "${_pkp}/core/pkp_journal_roles.cpp"
        "${_pkp}/core/pkp_journal_player.cpp"
        "${_pkp}/core/pkp_journal_quests.cpp"
        "${_pkp}/core/pkp_journal_items.cpp"
        "${_pkp}/core/pkp_journal_travel.cpp"
        "${_pkp}/core/pkp_journal_rooms.cpp"
        "${_pkp}/core/pkp_journal_interact.cpp"
        "${_pkp}/core/pkp_journal_services.cpp"
        "${_pkp}/core/pkp_journal_services_queue.cpp"
        "${_pkp}/core/pkp_journal_services_work.cpp"
        "${_pkp}/core/pkp_journal_services_requests.cpp"
        "${_pkp}/core/pkp_journal_services_shop.cpp"
        "${_pkp}/core/pkp_journal_services_discovery.cpp"
        "${_pkp}/core/pkp_game.cpp"
        "${_pkp}/core/pkp_link_digspots.cpp"
        "${_pkp}/core/pkp_link_trips.cpp"
        "${_pkp}/core/pkp_linkplay.cpp"
        "${_pkp}/core/pkp_mods.cpp"
        "${_pkp}/core/pkp_play_time.cpp"
        "${_pkp}/core/pkp_pokemon_cap.cpp"
        "${_pkp}/core/pkp_resident_census.cpp"
        "${_pkp}/core/pkp_save_files.cpp"
        "${_pkp}/core/pkp_save_uuid.cpp"
        "${_pkp}/core/pkp_settings.cpp"
        "${_pkp}/core/pkp_view_offset.cpp"
        # render
        "${_pkp}/render/pkp_render_size.cpp"
        "${_pkp}/render/pkp_dynres.cpp"
        "${_pkp}/render/pkp_render_targets.cpp"
        "${_pkp}/render/pkp_aspect.cpp"
        "${_pkp}/render/pkp_loading_backdrop.cpp"
        "${_pkp}/render/pkp_wide_text.cpp"
        "${_pkp}/render/pkp_frame_rate.cpp"
        "${_pkp}/render/pkp_gfx_heap.cpp"
        "${_pkp}/core/pkp_job_spin.cpp"
        "${_pkp}/render/pkp_quality.cpp"
        "${_pkp}/render/pkp_taa.cpp"
        "${_pkp}/render/pkp_shoulder_camera.cpp"
        "${_pkp}/render/pkp_view_projection.cpp"
        # input
        "${_pkp}/input/pkp_play.cpp"
        "${_pkp}/input/pkp_mouse_camera.cpp"
        "${_pkp}/input/pkp_photo_camera.cpp"
        "${_pkp}/input/pkp_mouse_mode.cpp"
        "${_pkp}/input/pkp_aim.cpp"
        "${_pkp}/input/pkp_aim_debug.cpp"
        "${_pkp}/input/pkp_touch.cpp"
        "${_pkp}/input/pkp_touch_controls.cpp"
        "${_pkp}/input/pkp_touch_icons.cpp"
        "${_pkp}/input/pkp_touch_mode.cpp"
        "${_pkp}/input/pkp_touch_move.cpp"
        "${_pkp}/input/pkp_touch_move_change.cpp"
        "${_pkp}/input/pkp_touch_photo.cpp"
        "${_pkp}/input/pkp_touch_pinch.cpp"
        "${_pkp}/input/pkp_touch_visibility.cpp"
        "${_pkp}/input/pkp_touch_world.cpp"
        "${_pkp}/input/pkp_jump.cpp"
        "${_pkp}/input/pkp_kbm.cpp"
        "${_pkp}/input/pkp_prompt_icons.cpp"
        "${_pkp}/input/pkp_baked_prompts.cpp"
        # ui
        "${_pkp}/ui/pkp_menu.cpp"
        "${_pkp}/ui/pkp_menu_scan.cpp"
        "${_pkp}/ui/pkp_menu_draw.cpp"
        "${_pkp}/ui/pkp_menu_pick.cpp"
        "${_pkp}/ui/pkp_menu_in_game.cpp"
        "${_pkp}/ui/pkp_options.cpp"
        "${_pkp}/ui/pkp_options_model.cpp"
        "${_pkp}/ui/pkp_options_capture.cpp"
        "${_pkp}/ui/pkp_options_mods.cpp"
        "${_pkp}/ui/pkp_options_rows.cpp"
        "${_pkp}/ui/pkp_options_time.cpp"
        "${_pkp}/ui/pkp_options_items.cpp"
        "${_pkp}/ui/pkp_options_online.cpp"
        "${_pkp}/ui/pkp_options_players.cpp"
        "${_pkp}/ui/pkp_player_session.cpp"
        "${_pkp}/ui/pkp_options_icons.cpp"
        "${_pkp}/ui/pkp_key_guide.cpp"
        "${_pkp}/ui/pkp_cross_guide.cpp"
        "${_pkp}/ui/pkp_prompt_scale.cpp"
        "${_pkp}/ui/pkp_title.cpp"
        "${_pkp}/ui/pkp_sort.cpp"
        "${_pkp}/ui/pkp_box_tabs.cpp"
        "${_pkp}/ui/pkp_box_tabs_carry.cpp"
        "${_pkp}/ui/pkp_box_tabs_move.cpp"
        "${_pkp}/ui/pkp_box_tabs_sort.cpp"
        "${_pkp}/ui/pkp_box_tabs_storage.cpp"
        "${_pkp}/ui/pkp_box_tabs_store.cpp"
        "${_pkp}/ui/pkp_craft.cpp"
        "${_pkp}/ui/pkp_save_now.cpp"
        "${_pkp}/ui/pkp_screens.cpp"
        "${_pkp}/ui/pkp_select.cpp"
        "${_pkp}/ui/pkp_menu_touch.cpp"
        "${_pkp}/ui/pkp_menu_walk.cpp"
        "${_pkp}/ui/pkp_touch_drag.cpp"
        "${_pkp}/ui/pkp_menu_scroll.cpp"
        "${_pkp}/ui/pkp_wheel_touch.cpp"
        "${_pkp}/ui/pkp_touch_feedback.cpp"
        "${_pkp}/ui/pkp_touch_guide.cpp"
        "${_pkp}/ui/pkp_touch_map.cpp"
        "${_pkp}/ui/pkp_touch_map_entries.cpp"
        "${_pkp}/ui/pkp_touch_map_prompts.cpp"
        "${_pkp}/ui/pkp_item_edit.cpp"
        "${_pkp}/ui/pkp_time.cpp")
    if(NXRT_TESTTOOLS)
        target_sources(nxrt_game_pkp PRIVATE
            "${_pkp}/test/pkp_coop_probe.cpp"
            "${_pkp}/test/pkp_movie_test.cpp"
            "${_pkp}/test/pkp_taa_probe.cpp"
            "${_pkp}/test/pkp_test_bridge.cpp"
            "${_pkp}/test/pkp_touch_probe.cpp")   # test-only features (pkp_game.cpp, NXRT_TESTTOOLS)
        target_include_directories(nxrt_game_pkp PRIVATE "${_rt}/src/net")   # win_sock.h for test/pkp_test_bridge.cpp
    endif()
    target_link_libraries(nxrt_game_pkp PUBLIC nxrt_game_pkp_core nxrt_gfx PRIVATE nxrt_miniz)
    target_sources(nxrt_game_pkp PRIVATE "${_pkp}/render/pkp_render_info.cpp")   # game::Info::render (nxrt/game_render.h)
    target_sources(nxrt_game_pkp PRIVATE "${_pkp}/core/pkp_strings.cpp")   # our own strings in the game's language (pkp_strings.h)
endif()
