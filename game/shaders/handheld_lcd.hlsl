// Cross-backend Handheld LCD & Palette-LUT Mood post-effect for ManaClub.
// Included inside Labrador's post_frame.hlsli wrapper (single pass).
// material_value(0): viewport rect in output pixels (x, y, width, height)
// material_value(1): (effective_scale, grid_strength, warmth, vignette_strength)
// material_value(2): (mood_strength, quant_levels, contrast, saturation)
// material_value(3): (shadow_r, shadow_g, shadow_b, 0.0)
// material_value(4): (mid_dark_r, mid_dark_g, mid_dark_b, 0.0)
// material_value(5): (mid_light_r, mid_light_g, mid_light_b, 0.0)
// material_value(6): (highlight_r, highlight_g, highlight_b, dither_strength)
// material_value(7): (accent_preserve, 0.0, 0.0, 0.0)

float4 material(MaterialInput input)
{
	const float4 vp = material_value(0);
	const float4 params = material_value(1);
	const float4 mood_cfg = material_value(2);
	const float2 px = input.output_pixel;
	const float4 base = scene_point(input.uv);

	// Single return avoids fxc X4000 warnings; positive checks also reject NaN.
	float4 result = base;
	if (vp.z > 0.0 && vp.w > 0.0 &&
		px.x >= vp.x && px.y >= vp.y &&
		px.x < vp.x + vp.z && px.y < vp.y + vp.w)
	{
		const float scale = (params.x > 1.0) ? params.x : 1.0;
		const float grid_strength = saturate(params.y);
		const float warmth = saturate(params.z);
		const float vignette_strength = saturate(params.w);
		const float mood_strength = (mood_cfg.x > 0.0) ? saturate(mood_cfg.x) : 0.0;

		float3 col = base.rgb;
		if (mood_strength > 0.0001)
		{
			// Skip LCD math completely when DisplayFilter::off + mood active
			// (all LCD params are 0).
			if (grid_strength > 0.0 || warmth > 0.0 || vignette_strength > 0.0)
			{
				const float2 cell_index = floor(px - vp.xy) + 1.0;
				const float2 phase = frac(cell_index / scale);
				const float2 edge_dist_px = min(phase, 1.0 - phase) * scale;
				const float2 line_weight = saturate(1.0 - edge_dist_px);
				const float seam = 0.5 * (line_weight.x + line_weight.y);
				const float grid_fade = smoothstep(1.75, 2.0, scale);
				const float mask = 1.0 - 0.28 * seam * grid_fade;
				const float grid = lerp(1.0, mask, grid_strength);

				const float3 warm_tint = float3(
					col.r * 1.03 + col.g * 0.02,
					col.g * 1.02 + col.r * 0.01,
					col.b * 0.94 + col.g * 0.02);
				col = lerp(col, warm_tint, warmth);
				col *= grid;

				const float2 uv_local = saturate((px - vp.xy) / vp.zw);
				const float2 centered = uv_local * 2.0 - 1.0;
				const float edge_dist = dot(centered, centered);
				const float vig = 1.0 - vignette_strength * saturate((edge_dist - 0.55) * 0.65);
				col *= vig;
				col = saturate(col);
			}

			const float quant_levels = (mood_cfg.y >= 2.0) ? mood_cfg.y : 0.0;
			const float safe_contrast = (mood_cfg.z > 0.0) ? clamp(mood_cfg.z, 0.25, 2.5) : 1.0;
			const float safe_saturation = (mood_cfg.w >= 0.0) ? clamp(mood_cfg.w, 0.0, 2.5) : 1.0;
			const float3 lut_shadow = saturate(material_value(3).rgb);
			const float3 lut_mid_dark = saturate(material_value(4).rgb);
			const float3 lut_mid_light = saturate(material_value(5).rgb);
			const float4 hi_and_dither = material_value(6);
			const float3 lut_highlight = saturate(hi_and_dither.rgb);
			const float dither_strength = (hi_and_dither.w > 0.0) ? saturate(hi_and_dither.w) : 0.0;
			const float accent_val = material_value(7).x;
			const float accent_preserve = (accent_val > 0.0) ? saturate(accent_val) : 0.0;

			const float3 contrast_col = saturate((col - 0.5) * safe_contrast + 0.5);
			const float max_c = max(contrast_col.r, max(contrast_col.g, contrast_col.b));
			const float min_c = min(contrast_col.r, min(contrast_col.g, contrast_col.b));
			const float pre_chroma = max_c - min_c;
			const float pre_luma = dot(contrast_col, float3(0.299, 0.587, 0.114));
			float3 graded =
				saturate(lerp(float3(pre_luma, pre_luma, pre_luma), contrast_col, safe_saturation));
			float luma = dot(graded, float3(0.299, 0.587, 0.114));

			// Branchless 4x4 Bayer ordered dither + optional palette quantization.
			if (quant_levels >= 2.0)
			{
				const float2 local_px = max(px - vp.xy, float2(0.0, 0.0));
				const float2 bayer_px = floor(local_px / scale);
				const float2 b0 = bayer_px - 2.0 * floor(bayer_px * 0.5);
				const float2 half_px = floor(bayer_px * 0.5);
				const float2 b1 = half_px - 2.0 * floor(half_px * 0.5);
				const float q0 = b0.x * 2.0 + b0.y * 3.0 - 4.0 * b0.x * b0.y;
				const float q1 = b1.x * 2.0 + b1.y * 3.0 - 4.0 * b1.x * b1.y;
				const float bayer = ((q0 * 4.0 + q1) + 0.5) / 16.0 - 0.5;
				const float steps = max(1.0, quant_levels - 1.0);
				const float dither_amp = dither_strength / steps;
				luma = saturate(floor(saturate(luma + bayer * dither_amp) * steps + 0.5) / steps);
				graded = saturate(floor(saturate(graded + bayer * dither_amp) * steps + 0.5) / steps);
			}

			// 4-stop smooth piecewise palette-LUT remap.
			const float t3 = saturate(luma) * 3.0;
			float3 lut_col = lerp(lut_shadow, lut_mid_dark, saturate(t3));
			lut_col = lerp(lut_col, lut_mid_light, saturate(t3 - 1.0));
			lut_col = lerp(lut_col, lut_highlight, saturate(t3 - 2.0));

			// Preserve vivid pre-desaturation accent chroma so mana pips remain legible
			// even on low-saturation/monochrome moods (e.g., pocket_green, midnight_noir).
			const float preserve = saturate(accent_preserve * smoothstep(0.18, 0.55, pre_chroma));
			const float3 mood_col = lerp(lut_col, contrast_col, preserve);
			col = lerp(col, mood_col, mood_strength);
			result = float4(saturate(col), base.a);
		}
		else
		{
			// Exact existing LCD path untouched for byte-identical golden parity.
			// Snap pixel offsets to integer indices inside the viewport so pixel
			// interpolation drift cannot shift the grid between D3D11 and GLSL/GLES.
			// Placing the grid seam on the trailing edge of each logical pixel makes
			// 2x, 3x, and 4x integer scales display a crisp uniform matrix instead of
			// cancelling out at half-integer pixel centres. A linear tent weight
			// combined additively across X and Y keeps total attenuation per cell
			// constant across fractional aspect_fit scales (avoiding moire beating).
			const float2 cell_index = floor(px - vp.xy) + 1.0;
			const float2 phase = frac(cell_index / scale);
			const float2 edge_dist_px = min(phase, 1.0 - phase) * scale;
			const float2 line_weight = saturate(1.0 - edge_dist_px);
			const float seam = 0.5 * (line_weight.x + line_weight.y);
			const float grid_fade = smoothstep(1.75, 2.0, scale);
			const float mask = 1.0 - 0.28 * seam * grid_fade;
			const float grid = lerp(1.0, mask, grid_strength);

			// Warm backlit handheld colour balance (gentle, preserves pixel contrast).
			const float3 warm_tint = float3(
				col.r * 1.03 + col.g * 0.02,
				col.g * 1.02 + col.r * 0.01,
				col.b * 0.94 + col.g * 0.02);
			col = lerp(col, warm_tint, warmth);
			col *= grid;

			// Soft edge bezel vignette across the portrait viewport.
			const float2 uv_local = saturate((px - vp.xy) / vp.zw);
			const float2 centered = uv_local * 2.0 - 1.0;
			const float edge_dist = dot(centered, centered);
			const float vig = 1.0 - vignette_strength * saturate((edge_dist - 0.55) * 0.65);
			col *= vig;

			result = float4(saturate(col), base.a);
		}
	}
	return result;
}
