#include "imgui.h"
#include "sysdeps.h"
#include "gui.h"
#include "gui/gui_handling.h"
#include "savestate.h"
#include <sys/stat.h>
#include <string>

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#include "imgui_panels.h"

static std::string get_file_timestamp(const char *filename) {
    struct stat st{};
    if (stat(filename, &st) == -1) {
        return "ERROR";
    }
    tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &st.st_mtime);
#else
    localtime_r(&st.st_mtime, &tm);
#endif
    char date_string[256];
    strftime(date_string, sizeof(date_string), "%c", &tm);
    return {date_string};
}

static bool show_delete_confirm_popup = false;
static bool show_alert_popup = false;
static std::string alert_title;
static std::string alert_message;

static void ShowAlert(const char *title, const char *message) {
    alert_title = title;
    alert_message = message;
    show_alert_popup = true;
}

static ImTextureID savestate_screenshot_tex = ImTextureID_Invalid;
static int savestate_screenshot_slot = -1;
// Set where the preview cannot go at once (a requester's callback runs after
// the panel queued its image for the frame); the panel drops it next frame.
static bool savestate_preview_stale = false;

static void ClearScreenshotTexture() {
    if (savestate_screenshot_tex != ImTextureID_Invalid) {
        gui_destroy_texture(savestate_screenshot_tex);
        savestate_screenshot_tex = ImTextureID_Invalid;
    }
    savestate_screenshot_slot = -1;
}

static void UpdateScreenshotTexture(int slot) {
    if (slot == savestate_screenshot_slot && savestate_screenshot_tex != ImTextureID_Invalid) return;

    if (slot != savestate_screenshot_slot) {
        ClearScreenshotTexture();
    }
    savestate_screenshot_slot = slot;

    if (!screenshot_filename.empty()) {
        SDL_Surface *surface = IMG_Load(screenshot_filename.c_str());
        if (surface) {
            savestate_screenshot_tex = gui_create_texture(surface, nullptr, nullptr);
            SDL_DestroySurface(surface);
        }
    }
}

void render_panel_savestates() {
    ImGui::Indent(4.0f);

    static int last_state_num = -1;
    bool force_reload = false;

    // Cached savestate file info, refreshed only when the target file changes or after a
    // save/delete - avoids stat()ing the savestate file twice on every frame.
    static bool ss_info_dirty = true;
    static char ss_info_path[MAX_DPATH] = "";
    static bool ss_info_has_state = false;
    static bool ss_info_exists = false;
    static std::string ss_info_filename;
    static std::string ss_info_timestamp;

    if (current_state_num != last_state_num) {
        gui_update();
        last_state_num = current_state_num;
        force_reload = true;
    }
    if (savestate_preview_stale) {
        savestate_preview_stale = false;
        force_reload = true;
    }

    if (ImGui::BeginTable("SavestatesTable", 2, ImGuiTableFlags_SizingStretchProp)) {
        // --- Left Column: Slots ---
        ImGui::TableSetupColumn("Slots", ImGuiTableColumnFlags_WidthFixed, BUTTON_WIDTH);
        ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        ImGui::TextDisabled("Slot");

        for (int i = 0; i < 15; ++i) {
            if (AmigaRadioButton(std::to_string(i).c_str(), &current_state_num, i)) {
                gui_update();
                last_state_num = current_state_num;
                force_reload = true;
            }
        }

        // --- Right Column: Details & Actions ---
        ImGui::TableNextColumn();
        // Different files loaded outside the panel share the same non-slot number.
        const bool path_changed = strncmp(ss_info_path, savestate_fname, MAX_DPATH) != 0;
        if (force_reload || path_changed)
            ClearScreenshotTexture();
        UpdateScreenshotTexture(current_state_num);
        ImGui::TextDisabled("State screenshot");
        if (ImGui::BeginChild("ScreenshotArea", ImVec2(0, 360), true)) {
            if (savestate_screenshot_tex != ImTextureID_Invalid) {
                ImVec2 region = ImGui::GetContentRegionAvail();
                ImGui::Image(savestate_screenshot_tex, region);
            } else {
                ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() * 0.5f - 50.0f, ImGui::GetWindowHeight() * 0.5f));
                ImGui::Text("(Preview)");
            }
        }
        ImGui::EndChild();

        ImGui::Spacing();

        if (ss_info_dirty || path_changed) {
            strncpy(ss_info_path, savestate_fname, MAX_DPATH);
            ss_info_path[MAX_DPATH - 1] = '\0';
            ss_info_dirty = false;
            ss_info_has_state = strlen(savestate_fname) > 0;
            ss_info_exists = false;
            if (ss_info_has_state) {
                struct stat st{};
                ss_info_exists = (stat(savestate_fname, &st) == 0);
                ss_info_filename = extract_filename(std::string(savestate_fname));
                ss_info_timestamp = ss_info_exists ? get_file_timestamp(savestate_fname) : std::string();
            }
        }

        if (ss_info_has_state) {
            if (ss_info_exists) {
                ImGui::Text("Filename: %s", ss_info_filename.c_str());
                ImGui::Text("%s", ss_info_timestamp.c_str());
            } else {
                ImGui::Text("Filename: No savestate found");
                ImGui::Text("%s", ss_info_filename.c_str());
            }
        } else {
            ImGui::Text("No savestate loaded");
            ImGui::TextUnformatted("\n");
        }

        const bool has_state = ss_info_has_state;

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Buttons
        float avail_w = ImGui::GetContentRegionAvail().x;
        float spacing = ImGui::GetStyle().ItemSpacing.x;
        float del_w = BUTTON_WIDTH;
        float slot_btn_w = (avail_w - del_w - spacing * 2) / 2.0f;
        float file_btn_w = (avail_w - spacing) / 2.0f;

        ImGui::BeginDisabled(!has_state);
        if (AmigaButton(ICON_FA_UPLOAD " Load from Slot", ImVec2(slot_btn_w, BUTTON_HEIGHT))) {
            if (emulating && strlen(savestate_fname) > 0) {
                if (const auto* reason = savestate_restore_error(savestate_fname)) {
                    ShowAlert("Loading savestate", reason);
                } else {
                    savestate_initsave(savestate_fname, 1, 1, true);
                    savestate_state = STATE_DORESTORE;
                    gui_running = false;
                }
            } else if (!emulating) {
                ShowAlert("Loading savestate", "Emulation hasn't started yet.");
            }
        }
        ImGui::SameLine();
        if (AmigaButton(ICON_FA_FLOPPY_DISK " Save to Slot", ImVec2(slot_btn_w, BUTTON_HEIGHT))) {
            if (!emulating) {
                ShowAlert("Saving state", "Emulation hasn't started yet.");
            } else if (const auto* reason = savestate_external_hdf_error()) {
                ShowAlert("Saving state", reason);
            } else {
                savestate_initsave(savestate_fname, 1, 0, true);
                if (save_state(savestate_fname, "...") > 0) {
                    if (create_screenshot()) {
                        save_thumb(screenshot_filename);
                        ClearScreenshotTexture();
                    }
                    ss_info_dirty = true; // file was just (re)written
                }
            }
        }
        ImGui::SameLine();
        if (AmigaButton(ICON_FA_TRASH_CAN " Delete", ImVec2(del_w, BUTTON_HEIGHT))) {
            if (strlen(savestate_fname) > 0) {
                show_delete_confirm_popup = true;
            }
        }
        ImGui::EndDisabled();

        ImGui::Spacing();

        if (AmigaButton(ICON_FA_UPLOAD " Load state...", ImVec2(file_btn_w, BUTTON_HEIGHT))) {
            // As Load from Slot: restores into the running emulation and
            // leaves the GUI, so nothing here can retarget the restore.
            if (emulating) {
                request_disk_selection(4, true);
            } else {
                ShowAlert("Loading savestate", "Emulation hasn't started yet.");
            }
        }
        ImGui::SameLine();
        if (AmigaButton(ICON_FA_FLOPPY_DISK " Save state...", ImVec2(file_btn_w, BUTTON_HEIGHT))) {
            if (emulating) {
                // The panel now shows the saved file, not a slot.
                request_disk_selection(5, false, [] {
                    current_state_num = 99;
                    last_state_num = 99;
                    savestate_preview_stale = true;
                    ss_info_dirty = true;
                });
            } else {
                ShowAlert("Saving state", "Emulation hasn't started yet.");
            }
        }

        ImGui::EndTable();
    }

    // --- Popups ---
    if (show_alert_popup) {
        ImGui::OpenPopup(alert_title.c_str());
        show_alert_popup = false;
    }
    if (ImGui::BeginPopupModal(alert_title.c_str(), NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", alert_message.c_str());
        ImGui::Separator();
        if (AmigaButton(ICON_FA_CHECK " OK", ImVec2(120, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (show_delete_confirm_popup) {
        ImGui::OpenPopup("Delete Configuration");
        show_delete_confirm_popup = false;
    }
    if (ImGui::BeginPopupModal("Delete Configuration", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Do you really want to delete the statefile?");
        ImGui::Text("This will also delete the corresponding screenshot.");
        ImGui::Separator();
        if (AmigaButton(ICON_FA_CHECK " Yes", ImVec2(120, 0))) {
            remove(savestate_fname);
            if (!screenshot_filename.empty()) remove(screenshot_filename.c_str());
            ClearScreenshotTexture();
            ss_info_dirty = true; // file was just deleted
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (AmigaButton(ICON_FA_XMARK " No", ImVec2(120, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
