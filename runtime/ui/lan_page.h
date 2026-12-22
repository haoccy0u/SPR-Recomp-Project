// Optional Windows page. The regular offline menu keeps its original tabs.
#pragma once
struct ImFontGlyphRangesBuilder;
void lan_page_font(ImFontGlyphRangesBuilder &ranges);
const char *lan_page_title();
void lan_page(float scale, bool focus_page);
