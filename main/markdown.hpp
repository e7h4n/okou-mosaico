// SPDX-License-Identifier: MIT
#pragma once
#include "lvgl.h"
#include <string>

namespace okou {

struct MarkdownFonts {
    const lv_font_t *body = nullptr;
    const lv_font_t *bold = nullptr;
    const lv_font_t *italic = nullptr;
    const lv_font_t *heading = nullptr;
    const lv_font_t *code = nullptr;
};

lv_obj_t *markdown_body(lv_obj_t *parent, const std::string &source, int width,
                        const MarkdownFonts &fonts, std::string &pinned_heading);

} // namespace okou
