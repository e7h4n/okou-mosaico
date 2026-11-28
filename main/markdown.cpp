// SPDX-License-Identifier: MIT
// GitHub-flavored Markdown renderer onto LVGL 9 spangroups, adapted from e7h4n/okou-zero.
#include "markdown.hpp"
#include "md4c.h"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <vector>

namespace okou {
namespace {

enum Style : unsigned { bold = 1, italic = 2, link = 4, code = 8, strike = 16 };

struct Run {
    std::string text;
    unsigned style;
};
using Cell = std::vector<Run>;
enum class Kind { paragraph, heading, code, rule, table };
struct Block {
    Kind kind;
    int indent;
    bool quoted;
    std::vector<Cell> cells;
};
struct List {
    bool ordered;
    unsigned next;
};

struct Document {
    std::vector<Block> blocks;
    std::vector<List> lists;
    std::vector<unsigned> styles{0};
    std::string marker;
    int quotes = 0;
    bool active = false;
    bool header_cell = false;
    std::size_t objects = 0;

    void start(Kind kind) {
        blocks.push_back({kind,
                          std::min(72, (quotes + static_cast<int>(lists.size())) * 12),
                          quotes > 0,
                          {Cell{}}});
        ++objects;
        active = true;
        if (!marker.empty()) {
            blocks.back().cells.front().push_back({marker, 0});
            marker.clear();
        }
    }

    void append(std::string_view text) {
        if (text.empty())
            return;
        if (!active)
            start(Kind::paragraph);
        auto &cell = blocks.back().cells.back();
        const unsigned style = styles.back() | (header_cell ? static_cast<unsigned>(bold) : 0U);
        if (cell.empty() || cell.back().style != style) {
            cell.push_back({{}, style});
            ++objects;
        }
        cell.back().text.append(text);
    }
};

void append_utf8(Document &d, unsigned cp) {
    if (!cp || cp > 0x10FFFFU || (cp >= 0xD800U && cp <= 0xDFFFU))
        cp = 0xFFFDU;
    char buf[4];
    std::size_t n = 0;
    if (cp <= 0x7FU) {
        buf[n++] = static_cast<char>(cp);
    } else if (cp <= 0x7FFU) {
        buf[n++] = static_cast<char>(0xC0U | (cp >> 6));
        buf[n++] = static_cast<char>(0x80U | (cp & 0x3FU));
    } else if (cp <= 0xFFFFU) {
        buf[n++] = static_cast<char>(0xE0U | (cp >> 12));
        buf[n++] = static_cast<char>(0x80U | ((cp >> 6) & 0x3FU));
        buf[n++] = static_cast<char>(0x80U | (cp & 0x3FU));
    } else {
        buf[n++] = static_cast<char>(0xF0U | (cp >> 18));
        buf[n++] = static_cast<char>(0x80U | ((cp >> 12) & 0x3FU));
        buf[n++] = static_cast<char>(0x80U | ((cp >> 6) & 0x3FU));
        buf[n++] = static_cast<char>(0x80U | (cp & 0x3FU));
    }
    d.append(std::string_view(buf, n));
}

int enter_block(MD_BLOCKTYPE type, void *detail, void *data) {
    auto &d = *static_cast<Document *>(data);
    switch (type) {
    case MD_BLOCK_QUOTE:
        ++d.quotes;
        d.active = false;
        break;
    case MD_BLOCK_UL:
        d.lists.push_back({false, 0});
        break;
    case MD_BLOCK_OL:
        d.lists.push_back({true, static_cast<MD_BLOCK_OL_DETAIL *>(detail)->start});
        break;
    case MD_BLOCK_LI: {
        const auto &item = *static_cast<MD_BLOCK_LI_DETAIL *>(detail);
        auto &list = d.lists.back();
        d.marker = list.ordered ? std::to_string(list.next++) + ". " : "• ";
        if (item.is_task)
            d.marker += item.task_mark == ' ' ? "[ ] " : "[x] ";
        d.active = false;
        break;
    }
    case MD_BLOCK_H:
        d.start(Kind::heading);
        break;
    case MD_BLOCK_HR:
        d.start(Kind::rule);
        break;
    case MD_BLOCK_CODE:
        d.start(Kind::code);
        break;
    case MD_BLOCK_P:
        d.start(Kind::paragraph);
        break;
    case MD_BLOCK_TR:
        d.start(Kind::table);
        d.blocks.back().cells.clear();
        break;
    case MD_BLOCK_TH:
    case MD_BLOCK_TD:
        d.blocks.back().cells.emplace_back();
        ++d.objects;
        d.header_cell = (type == MD_BLOCK_TH);
        break;
    default:
        break;
    }
    return d.objects > 1536;
}

int leave_block(MD_BLOCKTYPE type, void *, void *data) {
    auto &d = *static_cast<Document *>(data);
    if (type == MD_BLOCK_QUOTE)
        --d.quotes;
    if (type == MD_BLOCK_UL || type == MD_BLOCK_OL)
        d.lists.pop_back();
    if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
        d.header_cell = false;
    } else {
        if (type == MD_BLOCK_LI && !d.marker.empty())
            d.start(Kind::paragraph);
        d.active = false;
    }
    return 0;
}

int enter_span(MD_SPANTYPE type, void *, void *data) {
    auto &styles = static_cast<Document *>(data)->styles;
    unsigned flag = 0;
    switch (type) {
    case MD_SPAN_EM:
        flag = italic;
        break;
    case MD_SPAN_STRONG:
        flag = bold;
        break;
    case MD_SPAN_A:
        flag = link;
        break;
    case MD_SPAN_CODE:
        flag = code;
        break;
    case MD_SPAN_DEL:
        flag = strike;
        break;
    default:
        break;
    }
    styles.push_back(styles.back() | flag);
    return 0;
}

int leave_span(MD_SPANTYPE, void *, void *data) {
    static_cast<Document *>(data)->styles.pop_back();
    return 0;
}

int text_cb(MD_TEXTTYPE type, const char *value, MD_SIZE len, void *data) {
    auto &d = *static_cast<Document *>(data);
    std::string_view s(value, len);
    if (type == MD_TEXT_ENTITY && s.size() > 3 && s[1] == '#') {
        const bool hex = s[2] == 'x' || s[2] == 'X';
        unsigned cp = 0;
        std::from_chars(s.data() + (hex ? 3 : 2), s.data() + s.size() - 1, cp, hex ? 16 : 10);
        append_utf8(d, cp);
    } else if (type == MD_TEXT_ENTITY) {
        if (s == "&amp;")
            d.append("&");
        else if (s == "&lt;")
            d.append("<");
        else if (s == "&gt;")
            d.append(">");
        else if (s == "&quot;")
            d.append("\"");
        else if (s == "&apos;")
            d.append("'");
        else if (s == "&nbsp;")
            d.append(" ");
        else
            d.append(s);
    } else if (type == MD_TEXT_NULLCHAR) {
        d.append("\xEF\xBF\xBD");
    } else {
        d.append((type == MD_TEXT_BR || type == MD_TEXT_SOFTBR) ? "\n" : s);
    }
    return d.objects > 1536;
}

void shade(lv_obj_t *object, std::uint32_t color) {
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
}

int render_cell(lv_obj_t *body, const Cell &cell, const Block &block, int x, int y, int width,
                const MarkdownFonts &fonts) {
    auto *group = lv_spangroup_create(body);
    lv_obj_remove_style_all(group);
    lv_obj_set_pos(group, x, y);
    if (fonts.body)
        lv_obj_set_style_text_font(group, fonts.body, 0);
    lv_obj_set_style_text_color(group, lv_color_hex(0x263733), 0);

    const bool pre = (block.kind == Kind::code);
    if (pre) {
        shade(group, 0xdde2d1);
        lv_obj_set_style_radius(group, 6, 0);
    }
    for (const auto &run : cell) {
        auto *span = lv_spangroup_add_span(group);
        lv_span_set_text(span, run.text.c_str());
        auto *style = lv_span_get_style(span);
        const auto *font = block.kind == Kind::heading ? fonts.heading
                           : pre || (run.style & code) ? fonts.code
                           : (run.style & bold)        ? fonts.bold
                           : (run.style & italic)      ? fonts.italic
                                                       : fonts.body;
        if (font)
            lv_style_set_text_font(style, font);
        if (run.style & link)
            lv_style_set_text_color(style, lv_color_hex(0x275d54));
        if (run.style & code)
            lv_style_set_text_color(style, lv_color_hex(0x804520));
        const unsigned decor = ((run.style & link) ? LV_TEXT_DECOR_UNDERLINE : 0U) |
                               ((run.style & strike) ? LV_TEXT_DECOR_STRIKETHROUGH : 0U);
        if (decor)
            lv_style_set_text_decor(style, static_cast<lv_text_decor_t>(decor));
    }
    const int pad = pre ? 8 : 0;
    lv_obj_set_style_pad_hor(group, pad, 0);
    lv_obj_set_style_pad_ver(group, pre ? 6 : 0, 0);
    const int line_h = lv_font_get_line_height(lv_obj_get_style_text_font(group, LV_PART_MAIN));
    const int expand_h = lv_spangroup_get_expand_height(group, std::max(32, width - 2 * pad));
    const int height = std::max(line_h, expand_h + (pre ? 12 : 0));
    lv_obj_set_size(group, width, height);
    return height;
}

} // namespace

lv_obj_t *markdown_body(lv_obj_t *parent, const std::string &source, int width,
                        const MarkdownFonts &fonts, std::string &pinned_heading) {
    pinned_heading.clear();
    Document doc;
    const MD_PARSER parser{0,           MD_DIALECT_GITHUB | MD_FLAG_NOHTML,
                           enter_block, leave_block,
                           enter_span,  leave_span,
                           text_cb,     nullptr,
                           nullptr};
    if (md_parse(source.data(), source.size(), &parser, &doc) != 0 || doc.blocks.empty() ||
        (doc.blocks.size() == 1 && doc.blocks.front().kind == Kind::paragraph &&
         !doc.blocks.front().indent && doc.blocks.front().cells.front().size() == 1 &&
         doc.blocks.front().cells.front().front().text == source &&
         !doc.blocks.front().cells.front().front().style)) {
        auto *lbl = lv_label_create(parent);
        lv_obj_set_width(lbl, width);
        if (fonts.body)
            lv_obj_set_style_text_font(lbl, fonts.body, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0x263733), 0);
        lv_label_set_text(lbl, source.c_str());
        return lbl;
    }

    auto *body = lv_obj_create(parent);
    lv_obj_remove_style_all(body);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    if (doc.blocks.front().kind == Kind::heading && fonts.heading) {
        std::string title;
        for (const auto &run : doc.blocks.front().cells.front())
            title += run.text;
        lv_point_t sz{};
        lv_text_get_size(&sz, title.c_str(), fonts.heading, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= width && title.find('\n') == std::string::npos) {
            pinned_heading = std::move(title);
            doc.blocks.erase(doc.blocks.begin());
        }
    }

    int bottom = 0;
    for (const auto &block : doc.blocks) {
        const int left = block.indent;
        int top = bottom;
        if (block.kind == Kind::rule) {
            auto *rule = lv_obj_create(body);
            lv_obj_remove_style_all(rule);
            lv_obj_set_pos(rule, left, top + 4);
            lv_obj_set_size(rule, std::max(16, width - left), 1);
            shade(rule, 0xbcb5ae);
            bottom += 9;
        } else {
            const int cols = block.cells.size() > 3 ? 1 : static_cast<int>(block.cells.size());
            for (int i = 0; i < static_cast<int>(block.cells.size()); ++i) {
                if (i && i % cols == 0)
                    top = bottom;
                const int step = std::max(32, (width - left) / cols);
                bottom = std::max(bottom, top + render_cell(body, block.cells[i], block,
                                                            left + (i % cols) * step, top,
                                                            step - (cols > 1 ? 8 : 0), fonts));
            }
        }
        if (block.quoted) {
            auto *bar = lv_obj_create(body);
            lv_obj_remove_style_all(bar);
            lv_obj_set_pos(bar, std::max(0, left - 9), top);
            lv_obj_set_size(bar, 3, std::max(1, bottom - top));
            shade(bar, 0xab9b92);
        }
        bottom += 8;
    }
    lv_obj_set_size(body, width, std::max(0, bottom - 8));
    return body;
}

} // namespace okou
