#include <cstdint>
#include <iostream>
#include <vector>

#include "amiberry_autocrop_helpers.h"

static int failures;

static void expect_true(const bool actual, const char* message)
{
	if (!actual) {
		std::cerr << message << '\n';
		failures++;
	}
}

template<typename T>
static void expect_eq(const T actual, const T expected, const char* message)
{
	if (actual != expected) {
		std::cerr << message << ": expected " << expected << ", got " << actual << '\n';
		failures++;
	}
}

static AmiberryAutoCropPixelBuffer make_buffer(const std::vector<uint32_t>& pixels,
	const int width, const int height)
{
	return {
		reinterpret_cast<const uint8_t*>(pixels.data()),
		width,
		height,
		width * static_cast<int>(sizeof(uint32_t)),
		static_cast<int>(sizeof(uint32_t)),
		0x00ffffffu
	};
}

static void add_lower_content(std::vector<uint32_t>& pixels, const int width)
{
	for (int y = 26; y < 28; y++) {
		for (int x = 8; x < 24; x++) {
			pixels[y * width + x] = 0x0000ff00u;
		}
	}
}

static void add_colored_border(std::vector<uint32_t>& pixels, const int width,
	const int height, const uint32_t color)
{
	for (int y = 2; y < height - 2; y++) {
		for (int x = 2; x < width - 2; x++) {
			pixels[y * width + x] = color;
		}
	}
}

static void test_expands_to_connected_visible_content()
{
	constexpr int width = 40;
	constexpr int height = 40;
	std::vector<uint32_t> pixels(width * height, 0);
	add_lower_content(pixels, width);

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 6, 8, 20, 12 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Crop should expand to connected content below it");
	expect_eq(crop.x, 6, "Crop x should stay anchored");
	expect_eq(crop.y, 8, "Crop y should stay anchored");
	expect_eq(crop.w, 20, "Crop width should not change for bottom-only content");
	expect_eq(crop.h, 20, "Crop bottom should expand to include lower content");
}

static void test_ignores_distant_speck_when_content_expands()
{
	constexpr int width = 40;
	constexpr int height = 40;
	std::vector<uint32_t> pixels(width * height, 0);
	add_lower_content(pixels, width);
	pixels[39 * width + 39] = 0x00ffffffu;

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 6, 8, 20, 12 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Connected lower content should still expand the crop");
	expect_eq(crop.x, 6, "A distant speck must not move the crop left edge");
	expect_eq(crop.y, 8, "A distant speck must not move the crop top edge");
	expect_eq(crop.w, 20, "A distant speck must not widen the crop");
	expect_eq(crop.h, 20, "A distant speck must not extend the crop bottom");
}

static void test_ignores_scattered_outside_pixels()
{
	constexpr int width = 40;
	constexpr int height = 40;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int i = 0; i < 16; i++) {
		pixels[(22 + i) * width + (i * 2)] = 0x00ffffffu;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 6, 8, 20, 12 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(!changed, "Scattered outside pixels must not expand the crop");
	expect_eq(crop.w, 20, "Scattered pixels must not change crop width");
	expect_eq(crop.h, 12, "Scattered pixels must not change crop height");
}

static void test_preserves_diagonally_connected_content()
{
	constexpr int width = 40;
	constexpr int height = 40;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int i = 0; i < 16; i++) {
		pixels[(22 + i) * width + (1 + i)] = 0x00ffffffu;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 20, 8, 10, 12 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed,
		"Eight-neighbor scanning must keep diagonal content in one component");
	expect_eq(crop.x, 1, "Diagonal content should expand the crop left edge");
	expect_eq(crop.y, 8, "Diagonal content should retain the crop top edge");
	expect_eq(crop.w, 29, "Diagonal content should retain the crop right edge");
	expect_eq(crop.h, 30, "Diagonal content should expand the crop bottom edge");
}

static void test_crop_separates_outside_components()
{
	constexpr int width = 40;
	constexpr int height = 40;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int y = 12; y < 17; y++) {
		for (int x = 12; x < 15; x++) {
			pixels[y * width + x] = 0x00ffffffu;
		}
		for (int x = 25; x < 28; x++) {
			pixels[y * width + x] = 0x00ffffffu;
		}
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 15, 10, 10, 10 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(!changed,
		"The crop must not connect two individually sub-threshold components");
	expect_eq(crop.x, 15, "Separated components must not move the crop left edge");
	expect_eq(crop.w, 10, "Separated components must not widen the crop");
}

static void test_expands_to_visible_sprite_edge_content()
{
	constexpr int width = 40;
	constexpr int height = 40;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int y = 10; y < 18; y++) {
		pixels[y * width + 6] = 0x00ffffffu;
		pixels[y * width + 7] = 0x00ffffffu;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 20, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "A visible sprite strip outside DIW should expand the crop");
	expect_eq(crop.x, 6, "The crop should include the sprite's left edge");
	expect_eq(crop.w, 22, "The crop should preserve its right edge after sprite expansion");
}

static void test_keeps_crop_inside_non_black_border()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00aaaaaau;
	std::vector<uint32_t> pixels(width * height, 0);
	add_colored_border(pixels, width, height, border_color);

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(!changed, "A non-black border must not expand the hardware crop");
	expect_true(state.border.count > 0, "A consistent non-black border should be detected");
	expect_eq(state.border.rgb[0], border_color, "Detected border color should match the perimeter");
	expect_eq(crop.x, 8, "Outer black surface edge must not move the crop left");
	expect_eq(crop.y, 8, "Outer black surface edge must not move the crop top");
	expect_eq(crop.w, 24, "Outer black surface edge must not widen the crop");
	expect_eq(crop.h, 20, "Outer black surface edge must not increase crop height");
}

static void test_uniform_border_avoids_component_scan()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00aaaaaau;
	std::vector<uint32_t> pixels(width * height, border_color);

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(!changed, "A uniform border must not expand the crop");
	expect_true(state.visited.empty(), "A uniform border should bypass component scanning");
	expect_true(state.border.count > 0, "A uniform non-black border should be detected");
	expect_eq(state.border.rgb[0], border_color, "Uniform border color should be preserved");

	std::vector<uint16_t> pixels_16(width * height, 0xaaaau);
	const AmiberryAutoCropPixelBuffer buffer_16 {
		reinterpret_cast<const uint8_t*>(pixels_16.data()), width, height,
		width * static_cast<int>(sizeof(uint16_t)), static_cast<int>(sizeof(uint16_t)), 0xffffu
	};
	state = {};
	crop = { 8, 8, 24, 20 };
	expect_true(!amiberry_auto_crop_expand_to_visible_content(buffer_16, 16, false, crop, state),
		"A 16-bit uniform border must not expand the crop");
	expect_true(state.visited.empty(), "A 16-bit uniform border should use the fast path");
}

static void test_expands_past_non_black_border_for_real_content()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00aaaaaau;
	std::vector<uint32_t> pixels(width * height, 0);
	add_colored_border(pixels, width, height, border_color);
	for (int y = 30; y < 32; y++) {
		for (int x = 12; x < 28; x++) {
			pixels[y * width + x] = 0x0000ff00u;
		}
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Connected content should expand through a non-black border");
	expect_eq(crop.x, 8, "Bottom-only content should keep the crop x origin");
	expect_eq(crop.y, 8, "Bottom-only content should keep the crop y origin");
	expect_eq(crop.w, 24, "Bottom-only content should keep the crop width");
	expect_eq(crop.h, 24, "Crop should expand to the connected content bottom");
}

static void test_preserves_content_reaching_surface_edge()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00aaaaaau;
	std::vector<uint32_t> pixels(width * height, 0);
	add_colored_border(pixels, width, height, border_color);
	for (int y = 30; y < height; y++) {
		for (int x = 12; x < 28; x++) {
			pixels[y * width + x] = 0x0000ff00u;
		}
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Content reaching the surface edge should expand the crop");
	expect_eq(crop.x, 8, "Edge-reaching bottom content should keep the crop x origin");
	expect_eq(crop.y, 8, "Edge-reaching bottom content should keep the crop y origin");
	expect_eq(crop.w, 24, "Edge-reaching bottom content should keep the crop width");
	expect_eq(crop.h, 32, "Crop should include content through the surface bottom");
}

static void test_chooses_background_outside_origin_anchored_crop()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00aaaaaau;
	std::vector<uint32_t> pixels(width * height, 0);
	add_colored_border(pixels, width, height, border_color);
	pixels[0] = 0x00ff0000u;

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 0, 0, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(!changed, "An in-crop origin pixel must not become the surface background");
	expect_eq(crop.x, 0, "Origin-anchored crop must keep its x origin");
	expect_eq(crop.y, 0, "Origin-anchored crop must keep its y origin");
	expect_eq(crop.w, 24, "Cleared right edge must not widen an origin-anchored crop");
	expect_eq(crop.h, 20, "Cleared bottom edge must not increase crop height");
}

static void test_one_sided_uniform_content_is_not_border()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t content_color = 0x0000ff00u;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int x = 0; x < width; x++) {
		pixels[20 * width + x] = content_color;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 0, 0, width, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Uniform content on the only outside edge must remain visible");
	expect_true(state.border.count > 0, "Outside corners should provide a fallback background");
	expect_eq(state.border.rgb[0], 0u, "One-sided content must not become the border color");
	expect_eq(crop.x, 0, "Full-width content must keep the crop x origin");
	expect_eq(crop.y, 0, "Content below the crop must keep its y origin");
	expect_eq(crop.w, width, "Full-width content must keep the crop width");
	expect_eq(crop.h, 21, "Crop should expand through the adjacent content row");
}

static void test_ambiguous_perimeter_preserves_content()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t content_color = 0x0000ff00u;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int x = 4; x < 36; x++) {
		pixels[20 * width + x] = content_color;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 4, 0, 32, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Content on an ambiguous perimeter must remain visible");
	expect_true(state.border.count > 0, "Ambiguous perimeter should use surface background");
	expect_eq(state.border.rgb[0], 0u, "Ambiguous content must not become the border color");
	expect_eq(crop.x, 4, "Lower content must keep the crop x origin");
	expect_eq(crop.y, 0, "Top-aligned crop must keep its y origin");
	expect_eq(crop.w, 32, "Lower content must keep the crop width");
	expect_eq(crop.h, 21, "Crop should expand through ambiguous lower content");
}

static void test_mixed_perimeter_keeps_non_black_border()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00aaaaaau;
	constexpr uint32_t content_color = 0x0000ff00u;
	std::vector<uint32_t> pixels(width * height, 0);
	add_colored_border(pixels, width, height, border_color);
	for (int x = 8; x < 32; x++) {
		pixels[28 * width + x] = content_color;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Content on one side should expand a non-black border crop");
	expect_true(state.border.count > 0, "Other sides should confirm the non-black border");
	expect_eq(state.border.rgb[0], border_color,
		"One content side must not replace the non-black border color");
	expect_eq(crop.x, 8, "Mixed perimeter content must keep the crop x origin");
	expect_eq(crop.y, 8, "Mixed perimeter content must keep the crop y origin");
	expect_eq(crop.w, 24, "Mixed perimeter content must keep the crop width");
	expect_eq(crop.h, 21, "Crop should include content without including gray border");
}

static void test_two_sided_color_is_not_perimeter_majority()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t horizontal_color = 0x0000ff00u;
	constexpr uint32_t left_color = 0x00ff0000u;
	constexpr uint32_t right_color = 0x000000ffu;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int x = 8; x < 32; x++) {
		pixels[7 * width + x] = horizontal_color;
		pixels[28 * width + x] = horizontal_color;
	}
	for (int y = 8; y < 28; y++) {
		pixels[y * width + 7] = left_color;
		pixels[y * width + 32] = right_color;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "A two-of-four side color must remain visible content");
	expect_true(state.border.count > 0, "Split perimeter should use surface background");
	expect_eq(state.border.rgb[0], 0u, "A perimeter plurality must not become border color");
	expect_eq(crop.x, 7, "Visible left edge should expand the crop left");
	expect_eq(crop.y, 7, "Visible top edge should expand the crop upward");
	expect_eq(crop.w, 26, "Visible side edges should expand the crop width");
	expect_eq(crop.h, 22, "Visible horizontal edges should expand the crop height");
}

static void test_two_of_three_sides_is_not_border_confidence()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t content_color = 0x0000ff00u;
	std::vector<uint32_t> pixels(width * height, 0);
	for (int x = 0; x < 24; x++) {
		pixels[7 * width + x] = content_color;
		pixels[28 * width + x] = content_color;
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 0, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "A two-of-three side color must remain visible content");
	expect_true(state.border.count > 0, "Low-confidence perimeter should use surface background");
	expect_eq(state.border.rgb[0], 0u, "Two-of-three agreement must not become border color");
	expect_eq(crop.x, 0, "Left-aligned crop must keep its x origin");
	expect_eq(crop.y, 7, "Visible top edge should expand the crop upward");
	expect_eq(crop.w, 24, "Horizontal content must keep the crop width");
	expect_eq(crop.h, 22, "Visible top and bottom edges should expand crop height");
}

static void test_interlaced_border_weave_is_not_content()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t previous_field = 0x00100810u;
	constexpr uint32_t current_field = 0x00100c14u;
	std::vector<uint32_t> pixels(width * height, 0);
	// An interlaced display only redraws every other scanline per field, so a
	// change of the Amiga border color leaves two generations of it woven into
	// alternate rows. Both are border, not visible content.
	for (int y = 2; y < height - 2; y++) {
		for (int x = 2; x < width - 2; x++) {
			pixels[y * width + x] = (y & 1) ? current_field : previous_field;
		}
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, true, crop, state);

	expect_true(!changed, "An interlaced border weave must not expand the crop");
	expect_eq(state.border.count, 2, "Both woven generations must count as border");
	expect_eq(crop.x, 8, "A woven border must keep the crop x origin");
	expect_eq(crop.y, 8, "A woven border must keep the crop y origin");
	expect_eq(crop.w, 24, "A woven border must keep the crop width");
	expect_eq(crop.h, 20, "A woven border must keep the crop height");

	AmiberryAutoCropScanState progressive;
	AmiberryAutoCropRect progressive_crop{ 8, 8, 24, 20 };
	expect_true(amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, progressive_crop, progressive),
		"A progressive scan must still treat alternating rows as content");
}

static void test_settled_perimeter_carries_the_previous_field_border()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t previous_field = 0x00100810u;
	constexpr uint32_t current_field = 0x00100c14u;
	const AmiberryAutoCropRect crop{ 8, 12, 24, 20 };
	// The rows next to the crop settle on the current border a field before the
	// overscan further out does, so the weave is invisible to perimeter samples.
	std::vector<uint32_t> pixels(width * height, 0);
	for (int y = 2; y < height - 2; y++) {
		for (int x = 2; x < width - 2; x++) {
			pixels[y * width + x] = y >= crop.y - 4 && y < crop.y + crop.h + 4
				? current_field
				: ((y & 1) ? current_field : previous_field);
		}
	}

	AmiberryAutoCropScanState state;
	state.previous_border = amiberry_auto_crop_single_border(previous_field);
	AmiberryAutoCropRect carried = crop;
	expect_true(!amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, true, carried, state),
		"The previous field's border must not expand an interlaced crop");
	expect_eq(carried.y, crop.y, "A carried border must keep the crop y origin");
	expect_eq(carried.h, crop.h, "A carried border must keep the crop height");

	AmiberryAutoCropScanState unrelated;
	unrelated.previous_border = amiberry_auto_crop_single_border(0x00ff0000u);
	AmiberryAutoCropRect expanded = crop;
	expect_true(amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, true, expanded, unrelated),
		"An unrelated stale border must not hide the woven overscan");
}

static void test_edge_content_run_is_not_an_interlaced_border()
{
	constexpr int width = 40;
	constexpr int height = 40;
	constexpr uint32_t border_color = 0x00100810u;
	constexpr uint32_t content_color = 0x0000ff00u;
	std::vector<uint32_t> pixels(width * height, 0);
	add_colored_border(pixels, width, height, border_color);
	// Content hugging one edge covers a contiguous run of scanlines instead of
	// alternating ones, so it must not be mistaken for the other field.
	for (int y = 12; y < 24; y++) {
		for (int x = 6; x < 8; x++) {
			pixels[y * width + x] = content_color;
		}
	}

	AmiberryAutoCropScanState state;
	AmiberryAutoCropRect crop{ 8, 8, 24, 20 };
	const bool changed = amiberry_auto_crop_expand_to_visible_content(
		make_buffer(pixels, width, height), 16, false, crop, state);

	expect_true(changed, "Contiguous edge content must still expand the crop");
	expect_eq(crop.x, 6, "Visible left edge content should expand the crop left");
	expect_eq(crop.y, 8, "Left edge content must keep the crop y origin");
	expect_eq(crop.w, 26, "Visible left edge content should widen the crop");
	expect_eq(crop.h, 20, "Left edge content must keep the crop height");
}

// Zool AGA (#2890) sets COLOR00 a few pixels before the end of one scanline,
// which leaves a 13-hires-pixel stripe in the right border. The same Amiga
// content must weigh the same in every render mode: one scanline never widens
// the crop, four scanlines of the same width always do.
static void test_outside_threshold_counts_amiga_scanlines()
{
	constexpr uint32_t stripe_color = 0x00000099u;
	constexpr int modes[][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 2, 1 } };
	for (const auto& mode : modes) {
		const int hres = mode[0];
		const int vres = mode[1];
		const int width = 100 << hres;
		const int height = 60 << vres;
		const int stripe_x = 80 << hres;
		const int stripe_w = (13 << hres) / 2;
		const AmiberryAutoCropRect source{ 10 << hres, 5 << vres, 60 << hres, 40 << vres };
		const int threshold = amiberry_auto_crop_surface_pixels(16, hres, vres);
		for (const int lines : { 1, 4 }) {
			std::vector<uint32_t> pixels(width * height, 0);
			for (int y = 10 << vres; y < (10 + lines) << vres; y++) {
				for (int x = stripe_x; x < stripe_x + stripe_w; x++) {
					pixels[y * width + x] = stripe_color;
				}
			}

			AmiberryAutoCropScanState state;
			AmiberryAutoCropRect crop = source;
			const bool changed = amiberry_auto_crop_expand_to_visible_content(
				make_buffer(pixels, width, height), threshold, false, crop, state);

			if (lines == 1) {
				expect_true(!changed, "One border scanline must not widen the crop");
				expect_eq(crop.w, source.w, "One border scanline must keep the crop width");
			} else {
				expect_true(changed, "Several border scanlines must widen the crop");
				expect_eq(crop.x + crop.w, stripe_x + stripe_w,
					"Several border scanlines must widen the crop to their right edge");
			}
			expect_eq(crop.x, source.x, "Right border content must keep the crop x origin");
			expect_eq(crop.h, source.h, "Right border content must keep the crop height");
		}
	}
}

static void test_border_state_changes_reset_preserved_crop()
{
	constexpr uint32_t first_color = 0x00112233u;
	constexpr uint32_t second_color = 0x00445566u;
	const AmiberryAutoCropBorderColors none{};
	const AmiberryAutoCropBorderColors first =
		amiberry_auto_crop_single_border(first_color);
	const AmiberryAutoCropBorderColors second =
		amiberry_auto_crop_single_border(second_color);
	const AmiberryAutoCropBorderColors woven{ { first_color, second_color }, 2 };

	expect_true(amiberry_auto_crop_border_state_changed(first, none),
		"Losing a valid border must reset preserved crop bounds");
	expect_true(amiberry_auto_crop_border_state_changed(none, first),
		"Detecting a valid border must reset preserved crop bounds");
	expect_true(amiberry_auto_crop_border_state_changed(first, second),
		"Changing border color must reset preserved crop bounds");
	expect_true(amiberry_auto_crop_border_state_changed(first, woven),
		"Gaining a woven second border color must reset preserved crop bounds");
	expect_true(!amiberry_auto_crop_border_state_changed(first, first),
		"An unchanged valid border must preserve crop bounds");
	expect_true(!amiberry_auto_crop_border_state_changed(woven, woven),
		"An unchanged woven border must preserve crop bounds");
	expect_true(!amiberry_auto_crop_border_state_changed(none, none),
		"Ambiguous border samples must ignore stale colors");
}

static void test_horizontal_edge_jitter_tolerance()
{
	const AmiberryAutoCropRect stable{ 38, 24, 320, 200 };

	expect_true(amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 37, 24, 321, 200 }, 2),
		"A one-pixel left sprite extension should keep the stable crop");
	expect_true(amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 36, 24, 322, 200 }, 2),
		"A two-pixel left sprite extension should keep the stable crop");
	expect_true(amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 38, 24, 322, 200 }, 2),
		"A two-pixel right sprite extension should keep the stable crop");
	expect_true(amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 37, 24, 322, 200 }, 2),
		"A two-sided sprite expansion should keep the stable crop");
	expect_true(amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 39, 24, 318, 200 }, 2),
		"A two-sided sprite contraction should keep the stable crop");
	expect_true(!amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 37, 24, 320, 200 }, 2),
		"A one-pixel left crop translation must update the crop");
	expect_true(!amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 39, 24, 320, 200 }, 2),
		"A one-pixel right crop translation must update the crop");
	expect_true(!amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 36, 24, 321, 200 }, 2),
		"Mixed same-direction edge movement must update the crop");
	expect_true(!amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 35, 24, 323, 200 }, 2),
		"A larger horizontal expansion must update the crop");
	expect_true(!amiberry_auto_crop_rect_within_horizontal_tolerance(
		stable, { 38, 23, 320, 201 }, 2),
		"A vertical crop change must not be treated as horizontal jitter");
}

static void test_horizontal_edge_jitter_requires_sprite_source_attribution()
{
	const AmiberryAutoCropRect source{ 38, 24, 320, 200 };
	const AmiberryAutoCropRect stable{ 38, 24, 320, 200 };
	const AmiberryAutoCropRect left_expanded{ 37, 24, 321, 200 };
	const AmiberryAutoCropRect left_expanded_source{ 37, 24, 321, 200 };
	const AmiberryAutoCropRect right_expanded_source{ 38, 24, 322, 200 };

	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, source, stable, left_expanded,
		true, false, false, false, 2),
		"Previous sprite attribution must not hide a change when the source is unchanged");

	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, left_expanded_source, stable, left_expanded,
		false, false, true, false, 2),
		"An attributed left source extension should preserve the crop");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, left_expanded_source, stable, left_expanded,
		true, false, false, false, 2),
		"An unattributed left source extension must reset stabilization");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, left_expanded_source, stable, left_expanded,
		false, false, false, true, 2),
		"Right attribution must not cover a left source extension");
	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, left_expanded_source, stable, { 36, 24, 322, 200 },
		false, false, true, false, 2),
		"A small scan fringe on an attributed sprite edge should preserve the crop");

	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, right_expanded_source, stable, right_expanded_source,
		false, false, false, true, 2),
		"An attributed right source extension should preserve the crop");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, right_expanded_source, stable, right_expanded_source,
		false, true, false, false, 2),
		"An unattributed right source extension must reset stabilization");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, right_expanded_source, stable, right_expanded_source,
		false, false, true, false, 2),
		"Left attribution must not cover a right source extension");

	const AmiberryAutoCropRect both_expanded_source{ 37, 24, 323, 200 };
	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, both_expanded_source, stable, both_expanded_source,
		false, false, true, true, 2),
		"Two-sided source extensions should preserve the crop when both are attributed");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, both_expanded_source, stable, both_expanded_source,
		false, false, true, false, 2),
		"Two-sided source extensions require right attribution");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, both_expanded_source, stable, both_expanded_source,
		false, false, false, true, 2),
		"Two-sided source extensions require left attribution");

	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		left_expanded_source, source, left_expanded, stable,
		true, false, false, false, 2),
		"A left source contraction should use the previous sprite attribution");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		left_expanded_source, source, left_expanded, stable,
		false, false, false, false, 2),
		"A left source contraction without previous attribution must update the crop");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		left_expanded_source, source, left_expanded, stable,
		false, false, true, false, 2),
		"Current attribution must not cover a left source contraction");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		left_expanded_source, source, left_expanded, stable,
		false, true, false, false, 2),
		"Previous right attribution must not cover a left source contraction");
	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		left_expanded_source, source, { 36, 24, 322, 200 }, stable,
		true, false, false, false, 2),
		"A sprite edge contraction should also absorb its previous scan fringe");

	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		right_expanded_source, source, right_expanded_source, stable,
		false, true, false, false, 2),
		"A right source contraction should use the previous sprite attribution");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		right_expanded_source, source, right_expanded_source, stable,
		false, false, false, false, 2),
		"A right source contraction without previous attribution must update the crop");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		right_expanded_source, source, right_expanded_source, stable,
		true, false, false, false, 2),
		"Previous left attribution must not cover a right source contraction");

	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, { 37, 24, 320, 200 }, stable, left_expanded,
		true, true, true, true, 2),
		"A source translation must reset stabilization despite sprite attribution");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, { 38, 23, 320, 200 }, stable, left_expanded,
		true, true, true, true, 2),
		"A source y change must reset stabilization despite sprite attribution");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, { 38, 24, 320, 201 }, stable, left_expanded,
		true, true, true, true, 2),
		"A source height change must reset stabilization despite sprite attribution");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		source, { 35, 24, 323, 200 }, stable, { 35, 24, 323, 200 },
		false, false, true, false, 2),
		"A source change beyond tolerance must reset stabilization");
}

static void test_sprite_zero_scan_jitter_requires_exact_edge_evidence()
{
	const AmiberryAutoCropRect source{ 38, 24, 320, 200 };
	const AmiberryAutoCropRect stable{ 38, 24, 320, 200 };
	const AmiberryAutoCropHorizontalEvidence no_evidence{ 0, 0, false, false };
	const AmiberryAutoCropHorizontalEvidence left_evidence{ 37, 0, true, false };
	const AmiberryAutoCropHorizontalEvidence right_evidence{ 0, 359, false, true };

	expect_true(amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 37, 24, 321, 200 },
		no_evidence, left_evidence, 2),
		"A scan-only left expansion should use current sprite-0 evidence");
	expect_true(amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, { 37, 24, 321, 200 }, stable,
		left_evidence, no_evidence, 2),
		"A scan-only left contraction should use previous sprite-0 evidence");
	expect_true(amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 38, 24, 321, 200 },
		no_evidence, right_evidence, 2),
		"A scan-only right expansion should use current sprite-0 evidence");
	expect_true(amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, { 38, 24, 321, 200 }, stable,
		right_evidence, no_evidence, 2),
		"A scan-only right contraction should use previous sprite-0 evidence");

	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 37, 24, 321, 200 },
		no_evidence, no_evidence, 2),
		"Arbitrary scan-only content must not be classified as sprite jitter");
	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 36, 24, 322, 200 },
		no_evidence, left_evidence, 2),
		"Scan content beyond the sprite-0 edge must update the crop");
	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 37, 24, 322, 200 },
		no_evidence, left_evidence, 2),
		"Every changed scan edge must have matching sprite-0 evidence");
	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 37, 23, 321, 201 },
		no_evidence, left_evidence, 2),
		"A vertical scan change must update the crop");
	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 37, 24, 320, 200 },
		no_evidence, left_evidence, 2),
		"A scan translation must update the crop");
	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, { 37, 24, 321, 200 }, stable, { 37, 24, 321, 200 },
		no_evidence, left_evidence, 2),
		"A source geometry change must not use the scan-only path");
	expect_true(!amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
		source, source, stable, { 37, 24, 321, 200 },
		no_evidence, { 38, 0, true, false }, 2),
		"Sprite-0 evidence inside the source must not hide scan content");
}

static void test_sprite_jitter_preserves_large_nested_source_changes()
{
	const AmiberryAutoCropRect narrow_source{ 107, 48, 609, 400 };
	const AmiberryAutoCropRect wide_source{ 73, 48, 643, 400 };
	const AmiberryAutoCropRect stable{ 76, 48, 640, 400 };
	const AmiberryAutoCropRect edge_extended{ 72, 48, 644, 400 };

	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		narrow_source, wide_source, stable, edge_extended,
		false, false, true, false, 4),
		"A large attributed sprite-source expansion plus scan fringe must keep the stable crop");
	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		wide_source, narrow_source, edge_extended, stable,
		true, false, false, false, 4),
		"The matching sprite-source contraction must restore no crop movement");
	expect_true(amiberry_auto_crop_should_preserve_horizontal_jitter(
		{ 76, 48, 609, 400 }, { 76, 48, 643, 400 },
		stable, { 76, 48, 644, 400 },
		false, false, false, true, 4),
		"The equivalent attributed right-edge expansion must keep the stable crop");

	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		narrow_source, { 73, 48, 609, 400 }, stable, edge_extended,
		false, false, true, true, 4),
		"A translated source must not be classified as nested sprite jitter");
	expect_true(!amiberry_auto_crop_should_preserve_horizontal_jitter(
		narrow_source, wide_source, stable, { 71, 48, 645, 400 },
		false, false, true, false, 4),
		"A final crop change beyond tolerance must still update presentation");
}

static void test_vertical_transition_replaces_displaced_border_without_resizing()
{
	constexpr int width = 20;
	constexpr int height = 20;
	std::vector<uint32_t> pixels(width * height, 0);
	const AmiberryAutoCropRect previous{ 4, 4, 12, 8 };
	for (int y = 6; y < 14; y++) {
		for (int x = previous.x; x < previous.x + previous.w; x++) {
			pixels[y * width + x] = 0x0000ff00u;
		}
	}

	AmiberryAutoCropRect expanded{ 4, 4, 12, 10 };
	expect_true(amiberry_auto_crop_stabilize_vertical_transition(
		make_buffer(pixels, width, height), 16, previous, expanded, amiberry_auto_crop_single_border(0), 2),
		"New bottom content should replace a border strip without resizing");
	expect_eq(expanded.y, 6,
		"The stable crop should move down to follow the new content");
	expect_eq(expanded.h, 8,
		"Replacing displaced border must preserve the crop height");

	AmiberryAutoCropRect raw_union{ 4, 4, 12, 10 };
	expect_true(amiberry_auto_crop_stabilize_vertical_transition(
		make_buffer(pixels, width, height), 16, expanded, raw_union, amiberry_auto_crop_single_border(0), 2),
		"A repeated raw union should ignore the revealed border above the stable crop");
	expect_eq(raw_union.y, 6,
		"Repeated scan frames should retain the translated origin");
	expect_eq(raw_union.h, 8,
		"Repeated scan frames should retain the stable height");
}

static void test_vertical_transition_keeps_genuine_two_edge_content()
{
	constexpr int width = 20;
	constexpr int height = 20;
	std::vector<uint32_t> pixels(width * height, 0);
	const AmiberryAutoCropRect previous{ 4, 4, 12, 8 };
	AmiberryAutoCropRect expanded{ 4, 4, 12, 10 };
	for (int y = expanded.y; y < expanded.y + expanded.h; y++) {
		for (int x = expanded.x; x < expanded.x + expanded.w; x++) {
			pixels[y * width + x] = 0x0000ff00u;
		}
	}

	expect_true(!amiberry_auto_crop_stabilize_vertical_transition(
		make_buffer(pixels, width, height), 16, previous, expanded, amiberry_auto_crop_single_border(0), 2),
		"Visible pixels at both old and new edges must allow a real crop expansion");
	expect_eq(expanded.y, 4,
		"A genuine expansion should retain its original top edge");
	expect_eq(expanded.h, 10,
		"A genuine expansion should retain its larger height");
}

static void test_repeated_vertical_translation_does_not_form_a_union()
{
	const AmiberryAutoCropRect source{ 76, 34, 640, 400 };
	const AmiberryAutoCropRect translated{ 76, 48, 640, 400 };

	expect_true(amiberry_auto_crop_should_preserve_vertical_translation(
		source, translated, source, 16),
		"The unchanged hardware source must not undo an established crop translation");
	expect_true(amiberry_auto_crop_should_preserve_vertical_translation(
		source, translated, { 76, 34, 640, 414 }, 16),
		"The union of source and translated crop must retain the translated size");
	expect_true(!amiberry_auto_crop_should_preserve_vertical_translation(
		source, translated, { 76, 33, 640, 416 }, 16),
		"Content beyond both known positions must still expand the crop");
	expect_true(!amiberry_auto_crop_should_preserve_vertical_translation(
		source, { 76, 51, 640, 400 }, source, 16),
		"A translation beyond tolerance must not suppress a crop change");
	expect_true(!amiberry_auto_crop_should_preserve_vertical_translation(
		source, { 76, 48, 640, 400 }, { 75, 34, 641, 414 }, 16),
		"A simultaneous horizontal expansion must still update the crop");
	expect_true(!amiberry_auto_crop_should_preserve_vertical_translation(
		source, translated, { 76, 35, 640, 399 }, 16),
		"A candidate that no longer covers the source must not reuse stale geometry");
}

// Issue #2752: Full Metal Planete opens a 331 pixel display window over a 320
// pixel fetch, so the window's last 11 lores columns show only COLOR00.
static void test_window_wider_than_fetch_narrows_to_picture()
{
	AmiberryAutoCropPictureSpan span{};
	int left = 76;
	int right = 738;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, true, 76, 716);
	expect_eq(left, 76, "The window's left edge must stay where the fetch starts");
	expect_eq(right, 716, "The columns past the fetch must leave the crop");

	left = 76;
	right = 738;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, false, 0, 0);
	expect_eq(right, 716, "A frame without picture evidence must keep the narrowed crop");
}

static void test_fetch_wider_than_window_keeps_window()
{
	AmiberryAutoCropPictureSpan span{};
	int left = 76;
	int right = 716;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, true, 60, 732);
	expect_eq(left, 76, "A scrolling fetch wider than the window must keep its left edge");
	expect_eq(right, 716, "A scrolling fetch wider than the window must keep its right edge");

	span = {};
	left = 76;
	right = 716;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, true, 800, 900);
	expect_eq(left, 76, "A fetch outside the window must not move the crop");
	expect_eq(right, 716, "A fetch outside the window must not empty the crop");
}

static void test_scrolling_fetch_does_not_move_the_crop()
{
	AmiberryAutoCropPictureSpan span{};
	int left = 76;
	int right = 738;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, true, 76, 716);
	left = 76;
	right = 738;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, true, 82, 722);
	expect_eq(left, 76, "Scrolling right must not pull in the crop's left edge");
	expect_eq(right, 722, "Scrolling right must extend the crop to the new right edge");
	left = 76;
	right = 738;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, true, 76, 716);
	expect_eq(right, 722, "Scrolling back must not shrink the crop again");

	left = 60;
	right = 740;
	amiberry_auto_crop_limit_to_picture_span(span, left, right, false, 0, 0);
	expect_eq(left, 60, "A new display window must drop the previous window's span");
	expect_eq(right, 740, "A new display window without picture evidence must stay whole");
}

// The pointer (sprite 0) can move into the columns between the narrowed base
// and the display window; growing the crop over it would undo the narrowing.
static void test_pointer_inside_window_does_not_grow_crop()
{
	int left = 76;
	int right = 734;
	amiberry_auto_crop_ignore_growth_inside_window(left, right, 76, 716, 76, 738);
	expect_eq(right, 716, "Growth that stays inside the display window must be dropped");

	left = 60;
	right = 750;
	amiberry_auto_crop_ignore_growth_inside_window(left, right, 76, 716, 76, 738);
	expect_eq(left, 60, "Growth past the window's left edge must be kept");
	expect_eq(right, 750, "Growth past the window's right edge must be kept");
}

// Register windows of Warlock's Quest (game-db #89): the intro alternates the
// two game heights, and a short transition screen follows the title.
static constexpr AmiberryAutoCropRect base_title = { 74, 44, 640, 526 };
static constexpr AmiberryAutoCropRect base_transition = { 74, 248, 640, 322 };
static constexpr AmiberryAutoCropRect base_tall = { 74, 44, 640, 400 };
static constexpr AmiberryAutoCropRect base_short = { 74, 44, 640, 200 };
// Windows that do not contain each other, and the area covering both.
static constexpr AmiberryAutoCropRect base_top = { 0, 0, 640, 200 };
static constexpr AmiberryAutoCropRect base_middle = { 0, 100, 640, 200 };
static constexpr AmiberryAutoCropRect base_both = { 0, 0, 640, 300 };

static void expect_base(AmiberryAutoCropBaseHold& hold,
	const AmiberryAutoCropRect& base, const AmiberryAutoCropRect& expected,
	const char* message)
{
	const AmiberryAutoCropRect held = amiberry_auto_crop_hold_base(hold, base, 50);
	expect_eq(held.y, expected.y, message);
	expect_eq(held.h, expected.h, message);
}

static void keep_base(AmiberryAutoCropBaseHold& hold,
	const AmiberryAutoCropRect& base, const int frames)
{
	for (int frame = 0; frame < frames; frame++) {
		amiberry_auto_crop_hold_base(hold, base, 50);
	}
}

static void test_single_base_change_is_followed_at_once()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_tall, 60);
	expect_base(hold, base_short, base_short, "A steady display shrinks at once");
	keep_base(hold, base_short, 60);
	expect_base(hold, base_tall, base_tall, "A steady display grows at once");

	// Going back to the previous window after a second is not alternation.
	keep_base(hold, base_top, 60);
	amiberry_auto_crop_hold_base(hold, base_middle, 50);
	keep_base(hold, base_middle, 60);
	expect_base(hold, base_top, base_top, "A late return is followed as it is");
}

static void test_screen_transition_is_followed_at_once()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_title, 60);
	for (int frame = 0; frame < 4; frame++) {
		expect_base(hold, base_transition, base_transition,
			"The transition screen is followed");
	}
	expect_base(hold, base_tall, base_tall,
		"A third window soon after is followed as well");
}

static void test_alternating_nested_bases_hold_the_larger()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_tall, 60);
	expect_base(hold, base_short, base_short, "The first change is followed");
	expect_base(hold, base_tall, base_tall, "The way back is followed");
	for (int frame = 0; frame < 100; frame++) {
		expect_base(hold, base_short, base_tall, "An alternating base keeps the taller one");
		expect_base(hold, base_tall, base_tall, "The taller base stays");
	}
	keep_base(hold, base_tall, 60);
	expect_base(hold, base_short, base_short, "A steady second ends the alternation");

	// Going back within a second of the change is alternation.
	keep_base(hold, base_short, 29);
	expect_base(hold, base_tall, base_tall, "Back after half a second");
	expect_base(hold, base_short, base_tall, "Back and forth within a second is held");
}

static void test_alternating_bases_hold_their_union()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_top, 60);
	expect_base(hold, base_middle, base_middle, "The first change is followed");
	expect_base(hold, base_top, base_both, "Returning covers both windows");
	for (int frame = 0; frame < 100; frame++) {
		expect_base(hold, base_middle, base_both, "The lower window is covered");
		expect_base(hold, base_top, base_both, "The upper window is covered");
	}
	for (int frame = 0; frame < 49; frame++) {
		expect_base(hold, base_middle, base_both, "A lasting smaller window waits");
	}
	expect_base(hold, base_middle, base_middle, "A lasting smaller window is followed");
	expect_base(hold, base_short, base_short, "Following it ended the alternation");
}

// Windows taking turns inside a larger one must not be followed one by one.
static void test_alternation_inside_a_larger_base_settles()
{
	static constexpr AmiberryAutoCropRect base_full = { 0, 0, 640, 512 };
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_full, 60);
	amiberry_auto_crop_hold_base(hold, base_top, 50);
	amiberry_auto_crop_hold_base(hold, base_full, 50);
	for (int frame = 0; frame < 24; frame++) {
		expect_base(hold, base_top, base_full, "The larger window waits");
		expect_base(hold, base_middle, base_full, "The larger window waits");
	}
	expect_base(hold, base_top, base_full, "The larger window waits");
	expect_base(hold, base_middle, base_both, "Both smaller windows are covered");
	for (int frame = 0; frame < 100; frame++) {
		expect_base(hold, base_top, base_both, "The cover does not dip");
		expect_base(hold, base_middle, base_both, "The cover does not dip");
	}
}

// Windows that each stay longer than half the wait must not be taken for one
// lasting window, even when a whole half of a wait sees only one of them.
static void test_slow_alternation_stays_covered()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_top, 60);
	for (int frame = 0; frame < 40; frame++) {
		expect_base(hold, base_middle, base_middle, "The first change is followed");
	}
	for (int dwell = 0; dwell < 10; dwell++) {
		const AmiberryAutoCropRect& window = dwell & 1 ? base_middle : base_top;
		for (int frame = 0; frame < 40; frame++) {
			expect_base(hold, window, base_both, "Windows taking turns stay covered");
		}
	}
}

// A window that stays longer than the wait is followed, and the changes after it
// are no longer alternation.
static void test_dwell_longer_than_the_wait_is_followed()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_top, 60);
	amiberry_auto_crop_hold_base(hold, base_middle, 50);
	// The frame that starts the union, then 49 of the wait.
	for (int frame = 0; frame < 50; frame++) {
		expect_base(hold, base_top, base_both, "The wait has not passed");
	}
	for (int frame = 50; frame < 60; frame++) {
		expect_base(hold, base_top, base_top, "A lasting window is followed");
	}
	for (int frame = 0; frame < 60; frame++) {
		expect_base(hold, base_middle, base_middle, "The next change is followed");
	}
	for (int frame = 0; frame < 60; frame++) {
		expect_base(hold, base_top, base_top, "And the one after it");
	}
}

// A smaller window that ends the alternation has been steady for the whole wait,
// so going back to the larger one afterwards is not alternation.
static void test_followed_window_counts_as_steady()
{
	static constexpr AmiberryAutoCropRect base_inner = { 74, 100, 640, 100 };
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_tall, 60);
	amiberry_auto_crop_hold_base(hold, base_short, 50);
	amiberry_auto_crop_hold_base(hold, base_tall, 50);
	keep_base(hold, base_short, 60);
	expect_base(hold, base_tall, base_tall, "The way back is followed");
	expect_base(hold, base_inner, base_inner, "The next change is followed at once");
}

// While alternating, a screen transition can make the shrink take two steps.
static void test_transition_while_alternating_shrinks_in_two_steps()
{
	static constexpr AmiberryAutoCropRect base_full = { 0, 0, 640, 512 };
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_full, 60);
	amiberry_auto_crop_hold_base(hold, base_top, 50);
	amiberry_auto_crop_hold_base(hold, base_full, 50);
	for (int frame = 0; frame < 4; frame++) {
		expect_base(hold, base_middle, base_full, "The transition waits");
	}
	for (int frame = 0; frame < 45; frame++) {
		expect_base(hold, base_top, base_full, "The wait has not passed");
	}
	expect_base(hold, base_top, base_both, "First step covers the transition");
	for (int frame = 0; frame < 49; frame++) {
		expect_base(hold, base_top, base_both, "The second wait has not passed");
	}
	expect_base(hold, base_top, base_top, "Second step follows the window");
}

static void test_frames_without_a_window_and_resets()
{
	AmiberryAutoCropBaseHold hold{};
	keep_base(hold, base_top, 60);
	amiberry_auto_crop_hold_base(hold, base_middle, 50);
	for (int frame = 0; frame < 50; frame++) {
		amiberry_auto_crop_base_hold_steady(hold);
	}
	expect_base(hold, base_top, base_top, "Blank frames count as steady time");

	amiberry_auto_crop_hold_base(hold, base_middle, 50);
	hold = {};
	expect_base(hold, base_tall, base_tall, "A reset takes the first window");
	expect_base(hold, base_short, base_short, "A reset drops the alternation");
}

// Register window 58..716 x 38..550 on a 752-wide surface; a scroller in the
// side borders reaches 12..748 (Disorder's Megademo 2, #2758).
static constexpr AmiberryAutoCropRect retention_source = { 58, 38, 658, 512 };
static constexpr AmiberryAutoCropRect retention_wide = { 12, 38, 736, 512 };
static constexpr AmiberryAutoCropOutsideTiming retention_timing = { 25, 12, 75 };

static AmiberryAutoCropRect retain(AmiberryAutoCropOutsideRetention& state,
	AmiberryAutoCropRect fresh, const unsigned frame)
{
	amiberry_auto_crop_retain_outside_content(state, retention_source, fresh, frame,
		retention_timing);
	return fresh;
}

static bool confirm_unchanged(AmiberryAutoCropOutsideRetention& state,
	const unsigned frame, AmiberryAutoCropRect& kept)
{
	return amiberry_auto_crop_retention_confirm_unchanged(state, frame,
		retention_timing, kept);
}

// Pinball Illusions flashes full-width content for about 16 frames.
static void test_short_effect_does_not_grow_crop()
{
	AmiberryAutoCropOutsideRetention state{};
	amiberry_auto_crop_retention_reset(state, retention_source, 1);
	AmiberryAutoCropRect kept{};
	for (unsigned frame = 10; frame <= 26; frame++) {
		kept = retain(state, retention_wide, frame);
	}
	expect_eq(kept.w, retention_source.w, "A 16-frame effect must not grow the crop");
	kept = retain(state, retention_source, 27);
	for (unsigned frame = 28; frame <= 60; frame++) {
		expect_true(!confirm_unchanged(state, frame, kept),
			"An effect gone by the last scan must leave nothing to confirm");
	}
	kept = retain(state, retention_wide, 60);
	expect_eq(kept.w, retention_source.w, "A later effect must start its own count");
}

static void test_persistent_content_grows_crop()
{
	AmiberryAutoCropOutsideRetention state{};
	amiberry_auto_crop_retention_reset(state, retention_source, 1);
	AmiberryAutoCropRect kept{};
	// Animated content: a scan after every trigger back-off.
	for (unsigned frame = 10; frame < 37; frame += 9) {
		kept = retain(state, retention_wide, frame);
		expect_eq(kept.w, retention_source.w, "Content must persist before the crop grows");
	}
	kept = retain(state, retention_wide, 37);
	expect_eq(kept.x, retention_wide.x, "Persistent content must grow the left edge");
	expect_eq(kept.w, retention_wide.w, "Persistent content must grow the right edge");

	amiberry_auto_crop_retention_reset(state, retention_source, 1);
	retain(state, retention_wide, 10);
	kept = retain(state, retention_wide, 30);
	kept = retain(state, retention_wide, 40);
	expect_eq(kept.w, retention_source.w, "Looks further apart than the gap must start over");

	amiberry_auto_crop_retention_reset(state, retention_source, 1);
	retain(state, { 40, 38, 676, 512 }, 10);
	retain(state, retention_wide, 19);
	retain(state, retention_wide, 28);
	kept = retain(state, retention_wide, 37);
	expect_eq(kept.x, 40, "Growth must stop where every look saw content");

	// Static content: the scan sees it once, then the signature stays the same.
	amiberry_auto_crop_retention_reset(state, retention_source, 1);
	retain(state, retention_wide, 10);
	for (unsigned frame = 11; frame < 35; frame++) {
		expect_true(!confirm_unchanged(state, frame, kept),
			"Unchanged frames must not grow the crop before the content persisted");
	}
	expect_true(confirm_unchanged(state, 35, kept),
		"Unchanged outside regions must grow the crop once the content persisted");
	expect_eq(kept.x, retention_wide.x, "A confirmation without a scan must grow the crop");
	expect_true(!confirm_unchanged(state, 36, kept), "Kept content must leave nothing to confirm");
}

static void test_outside_content_expires_after_gaps()
{
	AmiberryAutoCropOutsideRetention state{};
	amiberry_auto_crop_retention_reset(state, retention_wide, 1);
	AmiberryAutoCropRect kept = retain(state, retention_source, 76);
	expect_eq(kept.w, retention_wide.w, "A side must stay kept through a gap");
	kept = retain(state, { 30, 38, 686, 512 }, 150);
	expect_eq(kept.x, retention_wide.x,
		"Partial content past the window must keep the side's full extent");
	expect_eq(kept.x + kept.w, retention_source.x + retention_source.w,
		"A side empty past the expiry must shrink");
	kept = retain(state, retention_source, 225);
	expect_eq(kept.x, retention_wide.x, "The expiry must count from the last sighting");
	kept = retain(state, retention_source, 226);
	expect_eq(kept.x, retention_source.x, "The other side must shrink after its expiry");
}

int main()
{
	test_expands_to_connected_visible_content();
	test_ignores_distant_speck_when_content_expands();
	test_ignores_scattered_outside_pixels();
	test_preserves_diagonally_connected_content();
	test_crop_separates_outside_components();
	test_expands_to_visible_sprite_edge_content();
	test_keeps_crop_inside_non_black_border();
	test_uniform_border_avoids_component_scan();
	test_expands_past_non_black_border_for_real_content();
	test_preserves_content_reaching_surface_edge();
	test_chooses_background_outside_origin_anchored_crop();
	test_one_sided_uniform_content_is_not_border();
	test_ambiguous_perimeter_preserves_content();
	test_mixed_perimeter_keeps_non_black_border();
	test_two_sided_color_is_not_perimeter_majority();
	test_two_of_three_sides_is_not_border_confidence();
	test_interlaced_border_weave_is_not_content();
	test_settled_perimeter_carries_the_previous_field_border();
	test_edge_content_run_is_not_an_interlaced_border();
	test_outside_threshold_counts_amiga_scanlines();
	test_border_state_changes_reset_preserved_crop();
	test_horizontal_edge_jitter_tolerance();
	test_horizontal_edge_jitter_requires_sprite_source_attribution();
	test_sprite_zero_scan_jitter_requires_exact_edge_evidence();
	test_sprite_jitter_preserves_large_nested_source_changes();
	test_vertical_transition_replaces_displaced_border_without_resizing();
	test_vertical_transition_keeps_genuine_two_edge_content();
	test_repeated_vertical_translation_does_not_form_a_union();
	test_window_wider_than_fetch_narrows_to_picture();
	test_short_effect_does_not_grow_crop();
	test_persistent_content_grows_crop();
	test_outside_content_expires_after_gaps();
	test_fetch_wider_than_window_keeps_window();
	test_scrolling_fetch_does_not_move_the_crop();
	test_pointer_inside_window_does_not_grow_crop();
	test_single_base_change_is_followed_at_once();
	test_screen_transition_is_followed_at_once();
	test_alternating_nested_bases_hold_the_larger();
	test_alternating_bases_hold_their_union();
	test_alternation_inside_a_larger_base_settles();
	test_slow_alternation_stays_covered();
	test_dwell_longer_than_the_wait_is_followed();
	test_followed_window_counts_as_steady();
	test_transition_while_alternating_shrinks_in_two_steps();
	test_frames_without_a_window_and_resets();
	return failures == 0 ? 0 : 1;
}
