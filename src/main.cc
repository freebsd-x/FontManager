// FontManager.xapp — Font Browser & Installer for FreeBSD-X
//
// Layout (860×580):
//   Title bar: "Font Manager" + search input + Install button
//   Main row:
//     Left panel (280px): scrollable font list (family + style rows)
//     Right panel (flex): preview — sample text in selected font,
//                          size selector, weight/style toggles,
//                          font info (path / format / type)
//   Footer (40px): selected font label + Remove button (user fonts only)

#include "font_style.h"
#include "shared/letter_case.h"
#include "xkit/list_view.h"
#include "xkit/widget.h"
#include "xkit/dialog.h"
#include "xkit/translator.h"
#include "xkit/application.h"
#include "xkit/xbus_client.h"
#include "xkit/file_dialog.h"
#include "shared/protocol.h"
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <cstring>
#include <cstdio>
#include <functional>
#include <algorithm>

using namespace fbx::xkit;
using namespace fbx::shared;

// ── App ───────────────────────────────────────────────────────────────────────

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    // ── Shared state ──────────────────────────────────────────────────────────
    auto all_fonts      = std::make_shared<std::vector<FontInfo>>();
    auto filter_str     = std::make_shared<std::string>("");
    auto selected_idx   = std::make_shared<int>(-1);   // index into all_fonts
    auto preview_size   = std::make_shared<float>(24.0f);
    auto preview_weight = std::make_shared<uint16_t>(400);
    auto status_str     = std::make_shared<std::string>("Loading fonts…");

    // Deferred widget pointers
    auto font_list_ptr   = std::make_shared<std::shared_ptr<ListViewWidget>>();
    auto shown           = std::make_shared<std::vector<int>>();   // the list's rows: indices into all_fonts
    auto preview_lbl_ptr = std::make_shared<std::shared_ptr<TextWidget>>();
    auto info_family_ptr = std::make_shared<std::shared_ptr<TextWidget>>();
    auto info_style_ptr  = std::make_shared<std::shared_ptr<TextWidget>>();
    auto info_path_ptr   = std::make_shared<std::shared_ptr<TextWidget>>();
    auto info_fmt_ptr    = std::make_shared<std::shared_ptr<TextWidget>>();
    auto info_type_ptr   = std::make_shared<std::shared_ptr<TextWidget>>();
    auto remove_btn_ptr  = std::make_shared<std::shared_ptr<ButtonWidget>>();
    auto status_lbl_ptr  = std::make_shared<std::shared_ptr<TextWidget>>();

    // Deferred lambdas
    auto rebuild_list    = std::make_shared<std::function<void()>>();
    auto apply_selection = std::make_shared<std::function<void()>>();
    auto refresh_fonts   = std::make_shared<std::function<void()>>();

    static XBusClient* g_xbus = nullptr;

    auto set_status = [status_lbl_ptr, status_str](const std::string& msg) {
        *status_str = msg;
        if (*status_lbl_ptr) (*status_lbl_ptr)->setText(fbx::xkit::tr(msg));
    };

    // ── Root ─────────────────────────────────────────────────────────────────
    auto root_col = std::make_shared<FlexColumn>();
    root_col->setBackgroundColor(ThemeRole::Background);

    return XApplication::Run(root_col, "/tmp/freebsdx.sock", /*sandboxed=*/false,
                             /*is_shell=*/false,
        [&](XBusClient& xbus) {
            g_xbus = &xbus;
            XApplication::setTitle(fbx::xkit::tr("Font Manager"));

            // Nothing's chosen: nothing's told of it.
            auto choose_none = [selected_idx, remove_btn_ptr, info_family_ptr, info_style_ptr, info_path_ptr, info_fmt_ptr, info_type_ptr]() {
                *selected_idx = -1;
                for (const auto& l : {info_family_ptr, info_style_ptr, info_path_ptr, info_fmt_ptr, info_type_ptr}) if (*l) (*l)->setText("");
                if (*remove_btn_ptr) (*remove_btn_ptr)->setBackgroundColor(ThemeRole::SurfaceRaised);
            };

            // ── refresh_fonts ─────────────────────────────────────────────────
            // (Two changes at once: the later reading counts, or each font would be there twice.)
            auto reading = std::make_shared<uint32_t>(0);
            *refresh_fonts = [all_fonts, rebuild_list, set_status, reading, selected_idx, choose_none]() {
                if (!g_xbus) return;
                const uint32_t mine = ++*reading;
                auto read = std::make_shared<std::vector<FontInfo>>();   // (the list stays as it was till it's all there)

                set_status(fbx::xkit::tr("Loading fonts…"));

                auto fetch = std::make_shared<std::function<void(uint32_t)>>();
                *fetch = [all_fonts, rebuild_list, set_status, fetch, reading, mine, read, selected_idx, choose_none](uint32_t page) {
                    FontPageRequest req{};
                    req.page_ = page;
                    g_xbus->Call("com.freebsdx.FontManager",
                        static_cast<uint32_t>(FontManagerOpcode::ListFonts),
                        {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                        [all_fonts, rebuild_list, set_status, fetch, page, reading, mine, read, selected_idx, choose_none](
                                const XBusMessage& r) {
                            if (mine != *reading) return;
                            FontListPage pg{};
                            std::memcpy(&pg, r.payload_, sizeof(pg));

                            if (pg.count_ > 0) {
                                pg.font_.family_[sizeof(pg.font_.family_)-1] = '\0';
                                pg.font_.style_[sizeof(pg.font_.style_)-1]   = '\0';
                                pg.font_.path_[sizeof(pg.font_.path_)-1]     = '\0';
                                pg.font_.format_[sizeof(pg.font_.format_)-1] = '\0';
                                read->push_back(pg.font_);
                            }

                            if (pg.has_more_) {
                                if (*fetch) (*fetch)(page + 1);
                            } else {
                                // The one that was chosen stays so, if it's still there.
                                const int was = *selected_idx;
                                std::string path, style;
                                if (was >= 0 && was < static_cast<int>(all_fonts->size())) path = (*all_fonts)[was].path_, style = (*all_fonts)[was].style_;
                                all_fonts->swap(*read);
                                const auto now = std::find_if(all_fonts->begin(), all_fonts->end(), [&](const FontInfo& f) { return !path.empty() && path == f.path_ && style == f.style_; });
                                if (now != all_fonts->end()) *selected_idx = static_cast<int>(now - all_fonts->begin()); else choose_none();
                                set_status(fbx::xkit::trf(all_fonts->size() == 1 ? "{0} font installed" : "{0} fonts installed",
                                                          {std::to_string(all_fonts->size())}));
                                if (*rebuild_list) (*rebuild_list)();
                            }
                        });
                };
                (*fetch)(0);
            };

            // ── apply_selection ───────────────────────────────────────────────
            *apply_selection = [all_fonts, selected_idx, preview_size, preview_weight,
                                preview_lbl_ptr, info_family_ptr, info_style_ptr,
                                info_path_ptr, info_fmt_ptr, info_type_ptr,
                                remove_btn_ptr]() {
                int idx = *selected_idx;
                if (idx < 0 || idx >= static_cast<int>(all_fonts->size())) return;

                const FontInfo& fi = (*all_fonts)[idx];

                // The sample, in the style chosen (the weights' buttons change it from there).
                *preview_weight = font_style::weight(fi.style_);
                if (*preview_lbl_ptr) {
                    auto* lbl = (*preview_lbl_ptr).get();
                    lbl->setFontFamily(std::string(fi.family_));
                    lbl->setFontSize(*preview_size);
                    lbl->setFontWeight(*preview_weight);
                    lbl->setFontStyle(font_style::slanted(fi.style_) ? 1 : 0);
                }

                // Update info labels
                if (*info_family_ptr) (*info_family_ptr)->setText(
                    fbx::xkit::trf("Family: {0}", {fi.family_}));
                if (*info_style_ptr)  (*info_style_ptr)->setText(
                    fbx::xkit::trf("Style: {0}", {fi.style_}));
                if (*info_path_ptr)   (*info_path_ptr)->setText(
                    fbx::xkit::trf("Path: {0}", {fi.path_}));
                if (*info_fmt_ptr)    (*info_fmt_ptr)->setText(
                    fbx::xkit::trf("Format: {0}", {fi.format_}));
                if (*info_type_ptr)   (*info_type_ptr)->setText(
                    fbx::xkit::tr(fi.is_user_installed_ ? "User-installed" : "System font"));

                // Enable Remove only for user fonts
                if (*remove_btn_ptr) {
                    bool can_remove = fi.is_user_installed_ != 0;
                    (*remove_btn_ptr)->setBackgroundColor(
                        can_remove ? ThemeRole::DangerFill
                                   : ThemeRole::SurfaceRaised);
                }
            };

            // ── rebuild_list ──────────────────────────────────────────────────
            *rebuild_list = [all_fonts, filter_str, selected_idx, shown, font_list_ptr]() {
                if (!*font_list_ptr) return;
                const auto toLower = [](const std::string& s) { return fbx::shared::lowerCase(s); };
                const std::string wanted = toLower(*filter_str);

                std::vector<ListRow> rows;
                size_t current = ListViewWidget::kNone;
                shown->clear();
                for (int i = 0; i < static_cast<int>(all_fonts->size()); ++i) {
                    const FontInfo& fi = (*all_fonts)[i];
                    if (!wanted.empty() && toLower(fi.family_).find(wanted) == std::string::npos &&
                        toLower(fi.style_).find(wanted) == std::string::npos) continue;
                    if (i == *selected_idx) current = rows.size();
                    ListRow row;
                    row.text = fi.family_;
                    row.detail = fi.style_;
                    rows.push_back(std::move(row));
                    shown->push_back(i);
                }
                (*font_list_ptr)->setRows(std::move(rows));
                (*font_list_ptr)->setCurrent(current);
            };

            // ── Title / search bar ────────────────────────────────────────────
            auto title_lbl = std::make_shared<TextWidget>(fbx::xkit::tr("Font Manager"), textSize(TextRole::Subtitle));
            title_lbl->setColor(ThemeRole::Text);

            auto search_input = std::make_shared<TextInputWidget>("");
            search_input->setPlaceholder(fbx::xkit::tr("Search fonts…"));
            search_input->setFlexGrow(1.0f);
            search_input->setFixedSize(0.0f, 28.0f);
            search_input->setPadding(8.0f);
            search_input->setBorderRadius(radius::control);
            search_input->setBackgroundColor(ThemeRole::Background);   // a field, set into the bar
            search_input->setOnChanged([filter_str, rebuild_list](const std::string& txt) {
                *filter_str = txt;
                if (*rebuild_list) (*rebuild_list)();
            });

            auto install_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("+ Install Font"),
                [set_status, refresh_fonts]() {
                    if (!g_xbus) return;
                    XFileDialog::openFile(
                        *g_xbus,
                        fbx::xkit::tr("Select font file"),
                        "font/*",
                        [set_status, refresh_fonts](const std::string& path) {
                            if (path.empty()) return;
                            FontInstallRequest req{};
                            std::strncpy(req.path_, path.c_str(), sizeof(req.path_) - 1);
                            g_xbus->Call("com.freebsdx.FontManager",
                                static_cast<uint32_t>(FontManagerOpcode::InstallFont),
                                {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                                [set_status, refresh_fonts](const XBusMessage& r) {
                                    FontStatusResponse resp{};
                                    std::memcpy(&resp, r.payload_, sizeof(resp));
                                    resp.message_[sizeof(resp.message_)-1] = '\0';
                                    set_status(resp.message_);
                                    // FontsChanged broadcast will trigger refresh
                                });
                        });
                });
            install_btn->setFontSize(textSize(TextRole::Body));
            install_btn->setFixedSize(120.0f, 28.0f);
            install_btn->setBackgroundColor(ThemeRole::AccentFill);

            auto title_row = std::make_shared<FlexRow>(
                std::vector<std::shared_ptr<Widget>>{ title_lbl, search_input, install_btn });
            title_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
            title_row->setFixedSize(0.0f, 44.0f);
            title_row->setPadding(10.0f);
            title_row->setGap(10.0f);
            title_row->setBackgroundColor(ThemeRole::Surface);

            // ── Left panel — font list ────────────────────────────────────────
            // (Only the rows in view are drawn: a row of widgets for each font kept the app
            // at a fifth of a processor core with nothing happening.)
            auto font_list = std::make_shared<ListViewWidget>();
            font_list->setPlain(true);
            font_list->setOnOpen([selected_idx, shown, apply_selection, font_list_ptr](size_t row) {
                if (row >= shown->size()) return;
                *selected_idx = (*shown)[row];
                (*font_list_ptr)->setCurrent(row);
                if (*apply_selection) (*apply_selection)();
            });
            *font_list_ptr = font_list;
            // The one the arrow keys went to is the one chosen: what's told, and removed, is its.
            XApplication::setOnFrame([selected_idx, shown, apply_selection, list = font_list.get()] {
                const size_t row = list->current();
                if (row >= shown->size() || (*shown)[row] == *selected_idx) return;
                *selected_idx = (*shown)[row];
                if (*apply_selection) (*apply_selection)();
                XApplication::requestFrame();
            });
            auto font_scroll = std::make_shared<ScrollViewWidget>(font_list);
            font_scroll->setFlexGrow(1.0f);

            auto left_hdr = std::make_shared<TextWidget>(fbx::xkit::tr("INSTALLED FONTS"), textSize(TextRole::Caption));
            left_hdr->setColor(ThemeRole::TextSecondary);
            left_hdr->setPadding(6.0f);

            auto left_hdr_row = std::make_shared<FlexRow>(
                std::vector<std::shared_ptr<Widget>>{ left_hdr });
            left_hdr_row->setFixedSize(0.0f, 26.0f);
            left_hdr_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
            left_hdr_row->setBackgroundColor(ThemeRole::Surface);

            auto left_panel = std::make_shared<FlexColumn>(
                std::vector<std::shared_ptr<Widget>>{ left_hdr_row, font_scroll });
            left_panel->setFixedSize(280.0f, 0.0f);
            left_panel->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
            left_panel->setBackgroundColor(ThemeRole::Surface);

            // ── Right panel — preview + info ──────────────────────────────────

            // Sample text input
            auto sample_input = std::make_shared<TextInputWidget>(
                "The quick brown fox jumps over the lazy dog. 0123456789");
            sample_input->setFixedSize(0.0f, 32.0f);
            sample_input->setOnChanged([preview_lbl_ptr](const std::string& txt) {
                if (*preview_lbl_ptr) (*preview_lbl_ptr)->setText(txt);
            });

            // Size selector buttons
            auto make_size_btn = [preview_size, preview_lbl_ptr, apply_selection](float sz) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "%g", sz);
                auto btn = std::make_shared<ButtonWidget>(std::string(buf) + "pt",
                    [sz, preview_size, preview_lbl_ptr, apply_selection]() {
                        *preview_size = sz;
                        if (*preview_lbl_ptr) (*preview_lbl_ptr)->setFontSize(sz);
                    });
                btn->setFontSize(textSize(TextRole::Caption));
                btn->setFixedSize(44.0f, 26.0f);
                btn->setBackgroundColor(ThemeRole::SurfaceRaised);
                return btn;
            };

            auto sizes_row = std::make_shared<FlexRow>(
                std::vector<std::shared_ptr<Widget>>{
                    make_size_btn(12.0f), make_size_btn(16.0f),
                    make_size_btn(24.0f), make_size_btn(32.0f),
                    make_size_btn(48.0f), make_size_btn(64.0f),
                    std::make_shared<Spacer>(0.0f, 1.0f, true) });
            sizes_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
            sizes_row->setFixedSize(0.0f, 36.0f);
            sizes_row->setPadding(4.0f);
            sizes_row->setGap(4.0f);
            sizes_row->setBackgroundColor(ThemeRole::Surface);

            // Weight buttons
            auto make_weight_btn = [preview_weight, preview_lbl_ptr](uint16_t w, const char* label) {
                auto btn = std::make_shared<ButtonWidget>(std::string(label),   // (a weight's name, as fonts call it)
                    [w, preview_weight, preview_lbl_ptr]() {
                        *preview_weight = w;
                        if (*preview_lbl_ptr) (*preview_lbl_ptr)->setFontWeight(w);
                    });
                btn->setFontSize(textSize(TextRole::Caption));
                btn->setFixedSize(60.0f, 26.0f);
                btn->setBackgroundColor(ThemeRole::SurfaceRaised);
                return btn;
            };

            auto weights_row = std::make_shared<FlexRow>(
                std::vector<std::shared_ptr<Widget>>{
                    make_weight_btn(300, "Light"),
                    make_weight_btn(400, "Regular"),
                    make_weight_btn(600, "SemiBold"),
                    make_weight_btn(700, "Bold"),
                    make_weight_btn(900, "Black"),
                    std::make_shared<Spacer>(0.0f, 1.0f, true) });
            weights_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
            weights_row->setFixedSize(0.0f, 36.0f);
            weights_row->setPadding(4.0f);
            weights_row->setGap(4.0f);
            weights_row->setBackgroundColor(ThemeRole::Surface);

            // Preview text
            auto preview_lbl = std::make_shared<TextWidget>(
                "The quick brown fox jumps over the lazy dog. 0123456789", textSize(TextRole::LargeTitle));   // (as fonts show it)
            preview_lbl->setColor(ThemeRole::Text);
            preview_lbl->setPadding(16.0f);
            preview_lbl->setWrap(true);   // (on as many lines as the pane needs, at any size)
            preview_lbl->setFlexGrow(1.0f);
            *preview_lbl_ptr = preview_lbl;

            auto preview_scroll = std::make_shared<ScrollViewWidget>(preview_lbl);
            preview_scroll->setFlexGrow(1.0f);

            auto preview_card = std::make_shared<FlexColumn>(
                std::vector<std::shared_ptr<Widget>>{ preview_scroll });
            preview_card->setFlexGrow(1.0f);
            preview_card->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
            preview_card->setBackgroundColor(ThemeRole::Surface);

            // Font info section
            auto make_info_lbl = []() {
                auto lbl = std::make_shared<TextWidget>("", textSize(TextRole::Caption));
                lbl->setColor(ThemeRole::TextSecondary);
                lbl->setPadding(2.0f);
                return lbl;
            };

            auto info_family = make_info_lbl();
            auto info_style  = make_info_lbl();
            auto info_path   = make_info_lbl();
            auto info_fmt    = make_info_lbl();
            auto info_type   = make_info_lbl();
            *info_family_ptr = info_family;
            *info_style_ptr  = info_style;
            *info_path_ptr   = info_path;
            *info_fmt_ptr    = info_fmt;
            *info_type_ptr   = info_type;

            auto info_col = std::make_shared<FlexColumn>(
                std::vector<std::shared_ptr<Widget>>{
                    info_family, info_style, info_path, info_fmt, info_type });
            info_col->setGap(2.0f);
            info_col->setPadding(8.0f);
            info_col->setFixedSize(0.0f, 104.0f);
            info_col->setBackgroundColor(ThemeRole::Surface);

            // Right panel assembly
            auto right_panel = std::make_shared<FlexColumn>(
                std::vector<std::shared_ptr<Widget>>{
                    sample_input,
                    sizes_row,
                    weights_row,
                    std::make_shared<DividerWidget>(0.5f),
                    preview_card,
                    std::make_shared<DividerWidget>(0.5f),
                    info_col });
            right_panel->setFlexGrow(1.0f);
            right_panel->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
            right_panel->setBackgroundColor(ThemeRole::Background);

            // ── Main content row ──────────────────────────────────────────────
            auto main_row = std::make_shared<FlexRow>(
                std::vector<std::shared_ptr<Widget>>{
                    left_panel,
                    std::make_shared<DividerWidget>(1.0f),
                    right_panel });
            main_row->setFlexGrow(1.0f);

            // ── Footer ────────────────────────────────────────────────────────
            auto status_lbl = std::make_shared<TextWidget>(fbx::xkit::tr("Ready"), textSize(TextRole::Body));
            status_lbl->setColor(ThemeRole::TextSecondary);
            status_lbl->setFlexGrow(1.0f);
            *status_lbl_ptr = status_lbl;
            set_status(fbx::xkit::tr("Loading fonts…"));

            auto remove_btn = std::make_shared<ButtonWidget>(fbx::xkit::tr("Remove Font"),
                [selected_idx, all_fonts, set_status, refresh_fonts]() {
                    int idx = *selected_idx;
                    if (idx < 0 || idx >= static_cast<int>(all_fonts->size())) {
                        set_status(fbx::xkit::tr("Select a user-installed font to remove."));
                        return;
                    }
                    const FontInfo& fi = (*all_fonts)[idx];
                    if (!fi.is_user_installed_) {
                        set_status(fbx::xkit::tr("System fonts cannot be removed."));
                        return;
                    }
                    // (The one chosen now: the list may be another by the time it's answered.)
                    const std::string path(fi.path_, strnlen(fi.path_, sizeof(fi.path_)));
                    Dialog::confirm("Remove this font?", fbx::xkit::trf("{0} is deleted from your fonts. This can't be undone.", {path.substr(path.rfind('/') + 1)}), "Remove Font", [path, set_status] {
                    if (!g_xbus) return;
                    FontRemoveRequest req{};
                    std::strncpy(req.path_, path.c_str(), sizeof(req.path_) - 1);
                    g_xbus->Call("com.freebsdx.FontManager",
                        static_cast<uint32_t>(FontManagerOpcode::RemoveFont),
                        {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                        [set_status](const XBusMessage& r) {
                            FontStatusResponse resp{};
                            std::memcpy(&resp, r.payload_, sizeof(resp));
                            resp.message_[sizeof(resp.message_)-1] = '\0';
                            set_status(resp.message_);
                            // FontsChanged broadcast triggers refresh
                        });
                    });
                });
            remove_btn->setFontSize(textSize(TextRole::Body));
            remove_btn->setFixedSize(110.0f, 28.0f);
            remove_btn->setBackgroundColor(ThemeRole::SurfaceRaised); // disabled look
            *remove_btn_ptr = remove_btn;

            auto footer_row = std::make_shared<FlexRow>(
                std::vector<std::shared_ptr<Widget>>{ status_lbl, remove_btn });
            footer_row->setCrossAxisAlignment(CrossAxisAlignment::Center);
            footer_row->setFixedSize(0.0f, 40.0f);
            footer_row->setPadding(8.0f);
            footer_row->setGap(8.0f);
            footer_row->setBackgroundColor(ThemeRole::Surface);

            // ── Assemble root ─────────────────────────────────────────────────
            root_col->addChild(title_row);
            root_col->addChild(std::make_shared<DividerWidget>(1.0f));
            root_col->addChild(main_row);
            root_col->addChild(std::make_shared<DividerWidget>(1.0f));
            root_col->addChild(footer_row);

            // ── Initial font load ─────────────────────────────────────────────
            if (*refresh_fonts) (*refresh_fonts)();

            // ── XBus broadcast: FontsChanged ──────────────────────────────────
            xbus.OnBroadcast([refresh_fonts](const XBusMessage& msg) {
                if (XFileDialog::handleBroadcast(msg)) return;      // the font that was picked
                if (std::strcmp(msg.service_name_, "com.freebsdx.FontManager") == 0 &&
                    msg.opcode_ == static_cast<uint32_t>(FontManagerOpcode::FontsChanged)) {
                    if (*refresh_fonts) (*refresh_fonts)();
                }
            });
        });
}
