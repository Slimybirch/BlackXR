#include "xr.h"
#include <algorithm>
#include <iterator>

#include <toml++/toml.hpp>
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#include "app/app.h"
#include "audio/output.h"
#include "common/menu.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "core/log.h"
#include "d3d/stereo.h"
#include "game/coop.h"

namespace game {

void VrPad(input::Pad& pad);  // vr_body.cpp: a real crouch holds the crouch button

namespace {

// port 0 has the touch controls, the keyboard and mouse; the game sees no input while the panel is open
void Pad(int port, input::Pad& pad) {
    input::SeenPad(pad);
    // co-op's "get me out of here", both sticks clicked a second: the raw buttons, before the panel or a real crouch
    // changes them (in vr the controllers' stick clicks are these bits too)
    coop::PadRescue(port, pad.buttons);
    if (port == 0) pad.connected = true;
    if (app::MenuOpen() && !xr::Active()) pad = input::Pad{.connected = pad.connected};
    else if (port == 0) {
        input::Keyboard(pad);
        VrPad(pad);
    }
}

// no vibration while the keyboard and mouse are in use
void Rumble(int port, uint16_t& left, uint16_t& right) {
    if (port != 0 || !input::KeyboardActive()) return;
    left = 0;
    right = 0;
}

// what the options list cannot hold
void Load(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    Options& o = Opt();
    if (!t.contains("intro_seen")) o.intro_seen = true;  // settings from before it: not a first run
    o.mouse_sensitivity = float(t["mouse_sensitivity"].value_or(double(o.mouse_sensitivity)));
    // the touch screen followed the mouse's before it had its own: a player's choice carries over
    o.touch_sensitivity = float(t["touch_sensitivity"].value_or(double(o.mouse_sensitivity)));
    o.left_sensitivity = float(t["left_stick_sensitivity"].value_or(double(o.left_sensitivity)));
    o.right_sensitivity = float(t["right_stick_sensitivity"].value_or(double(o.right_sensitivity)));
    o.coop_nickname = coop::CleanNickname(t["coop_nickname"].value_or(o.coop_nickname));
    o.coop_host = t["coop_host"].value_or(o.coop_host);
    std::string language = t["language"].value_or(o.language);
    bool known = std::find(std::begin(kLanguages), std::end(kLanguages), language) != std::end(kLanguages);
    if (known) o.language = language;
    if (const toml::table* keys = t["keys"].as_table())
        for (auto&& [id, value] : *keys)
            if (auto v = value.value<std::string>()) o.keys[std::string(id.str())] = *v;
}

// MSAA 2X on a Quest 3 or 3S until the player says otherwise (user 2026-12-27: 2 fps in the heaviest fights; the quest 2
// has no room for it). Once: settings saved before it have it off without anyone having chosen that, and an OFF chosen
// after it stays. FXAA and SSAA are the player's own choice, left alone
void Quest3Default() {
#if defined(__ANDROID__)
    if (Opt().msaa_default_done || !stereo::MsaaHere()) return;
    char model[PROP_VALUE_MAX] = {};
    __system_property_get("ro.product.model", model);
    if (std::string(model).rfind("Quest 3", 0) != 0) return;
    Opt().msaa_default_done = true;
    if (Opt().anti_aliasing == 0) Opt().anti_aliasing = 3;
    LOGR("settings: %s's default anti-aliasing given, now %u", model, Opt().anti_aliasing);
#endif
}

// after the settings load, before boot
void Init() {
    if (Opt().anti_aliasing > 2 && !stereo::MsaaHere()) Opt().anti_aliasing = 0;
    Quest3Default();
    BootLanguage();  // latched before the options can change the setting
    input::LoadBindings();
    audio::SetOutputMode(Opt().audio_output);
    coop::Init();  // the co-op's settings and socket, before boot
}

void Save(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    const Options& o = Opt();
    t.insert("coop_nickname", o.coop_nickname);
    t.insert("coop_host", o.coop_host);
    t.insert("mouse_sensitivity", double(o.mouse_sensitivity));
    t.insert("touch_sensitivity", double(o.touch_sensitivity));
    t.insert("left_stick_sensitivity", double(o.left_sensitivity));
    t.insert("right_stick_sensitivity", double(o.right_sensitivity));
    t.insert("language", o.language);
    toml::table keys;
    for (const auto& [id, value] : o.keys) keys.insert(id, value);
    t.insert("keys", keys);
}

}  // namespace

Options& Opt() {
    static Options o;
    return o;
}

const std::string& BootLanguage() {
    static const std::string language = Opt().language;
    return language;
}

}  // namespace game

const app::GameInfo app::kGame = {
    .title = L"Black",
    .short_title = L"Black",
    .name = L"Black",
    .log = "black",
    .settings = "black.toml",
    .splash = nullptr,
    .missing = L"Put the game in the Black folder on the phone's storage: its disc image (.iso), or default.xbe with "
               L"GlobData.bin and the chars, data, export, language, levels, sound and videos folders beside it.",
    .images = {{"default.xbe", "Black"}},
    .options = {{"skip_intros", &game::Opt().skip_intros, nullptr},
                {"intro_film", &game::Opt().intro_film, nullptr},
                {"intro_seen", &game::Opt().intro_seen, nullptr},
                {"fps_counter", &game::Opt().fps_counter, nullptr},
                {"reload_blur", &game::Opt().reload_blur, nullptr},
                {"bloom", &game::Opt().bloom, nullptr},
                {"fog", &game::Opt().fog, nullptr},
                {"anti_aliasing", nullptr, &game::Opt().anti_aliasing},
                {"msaa_default_done", &game::Opt().msaa_default_done, nullptr},
                {"hdr", &game::Opt().hdr, nullptr},
                {"fmv_scale", nullptr, &game::Opt().fmv_scale},
                {"screen_filter", nullptr, &game::Opt().screen_filter},
                {"invert_mouse", &game::Opt().invert_mouse, nullptr},
                {"hold_aim", &game::Opt().hold_aim, nullptr},
                {"walk_speed", nullptr, &game::Opt().walk_speed},
                {"left_stick_deadzone", nullptr, &game::Opt().left_deadzone},
                {"right_stick_deadzone", nullptr, &game::Opt().right_deadzone},
                {"fov", nullptr, &game::Opt().fov},
                {"draw_distance", nullptr, &game::Opt().draw_distance},
                {"vr_snap_turn", nullptr, &game::Opt().vr_snap_turn},
                {"vr_grip_toggle", &game::Opt().vr_grip_toggle, nullptr},
                {"vr_manual_reload", &game::Opt().vr_manual_reload, nullptr},
                {"vr_totest_on", &game::Opt().vr_totest, nullptr},
                {"vr_gunstock", &game::Opt().vr_gunstock, nullptr},
                {"vr_turn_speed", nullptr, &game::Opt().vr_turn_speed},
                {"vr_view_height", nullptr, &game::Opt().vr_view_height},
                {"vr_hd_textures", &game::Opt().vr_hd_textures, nullptr},
                {"vr_dump_textures", &game::Opt().vr_dump_textures, nullptr},
                {"vr_reticle", &game::Opt().vr_reticle, nullptr},
                {"vr_reticle_size", nullptr, &game::Opt().vr_reticle_size},
                {"vr_wrist_hud", &game::Opt().vr_wrist_hud, nullptr},
                {"ragdoll_deaths", &game::Opt().ragdoll, nullptr},  // (was "ragdoll", saved on when it defaulted on)
                {"vr_arms", nullptr, &game::Opt().vr_arms},
                {"vr_wall_pull", &game::Opt().vr_wall_pull, nullptr},
                {"vr_setup_done", &game::Opt().vr_setup_done, nullptr},
                {"vr_launcher_tips_done", &game::Opt().vr_launcher_tips_done, nullptr},
                {"coop", nullptr, &game::Opt().coop},
                {"coop_port", nullptr, &game::Opt().coop_port},
                {"coop_room_codes", &game::Opt().coop_room_codes, nullptr},
                {"coop_mic_muted", &game::Opt().coop_mic_muted, nullptr},
                {"coop_voice_volume", nullptr, &game::Opt().coop_voice_volume},
                {"coop_max_players", nullptr, &game::Opt().coop_max_players},
                {"onslaught_won", nullptr, &game::Opt().onslaught_won},
                {"onslaught_waves", nullptr, &game::Opt().onslaught_waves},
                {"vr_vignette", nullptr, &game::Opt().vr_vignette},
                {"vr_seated", &game::Opt().vr_seated, nullptr},
                {"vr_refresh", nullptr, &game::Opt().vr_refresh},
                {"vr_dynamic_res", &game::Opt().vr_dynamic_res, nullptr},
                {"screen_shake_on", &game::Opt().vr_screen_shake, nullptr},  // (was "vr_screen_shake", saved on when it defaulted on)
                {"menu_videos", &game::Opt().menu_videos, nullptr},
                {"vr_ak_original", &game::Opt().vr_ak_original, nullptr},
                {"vr_elbow_tracking", &game::Opt().vr_elbow_tracking, nullptr},
                {"vr_lighting", &game::Opt().vr_lighting, nullptr},
                {"vr_sharpening", nullptr, &game::Opt().vr_sharpening},
                {"vr_gun_angle", nullptr, &game::Opt().vr_gun_angle},
                {"vr_stock_height", nullptr, &game::Opt().vr_stock_height},
                {"dynamic_resolution", &game::Opt().dynamic_resolution, nullptr},
                {"dynamic_target_fps", nullptr, &game::Opt().dynamic_target_fps},
                {"dynamic_min_percent", nullptr, &game::Opt().dynamic_min_percent},
                {"dynamic_max_percent", nullptr, &game::Opt().dynamic_max_percent},
                {"dynamic_hold", nullptr, &game::Opt().dynamic_hold},
                {"viewmodel_fov", nullptr, &game::Opt().viewmodel_fov},
                {"audio_output", nullptr, &game::Opt().audio_output},
                {"infinite_ammo", &game::Opt().infinite_ammo, nullptr},
                {"rapid_fire", nullptr, &game::Opt().rapid_fire},
                {"vr_steady", nullptr, &game::Opt().vr_steady},
                {"no_recoil", &game::Opt().no_recoil, nullptr},  // (VR SETTINGS' RECOIL)
                {"game_speed", nullptr, &game::Opt().game_speed},
                {"god_mode", &game::Opt().god_mode, nullptr},
                {"one_hit_kill", &game::Opt().one_hit_kill, nullptr},
                {"infinite_grenades", &game::Opt().infinite_grenades, nullptr},
                {"unlock_levels", &game::Opt().unlock_levels, nullptr},
                {"unlock_black_ops", &game::Opt().unlock_black_ops, nullptr},
                {"esp", &game::Opt().esp, nullptr},
                {"aimbot", &game::Opt().aimbot, nullptr}},
    .load = game::Load,
    .save = game::Save,
    .init = game::Init,
    .loaded = nullptr,
    .window = nullptr,
    .message = nullptr,
    .ui = app::DrawUi,
    .pad = game::Pad,
    .rumble = game::Rumble,
};
