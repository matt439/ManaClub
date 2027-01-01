// Cross-backend Handheld LCD pixel post-effect for ManaClub.
// Included inside Labrador's post_frame.hlsli wrapper.
// material_value(0): viewport rect in output pixels (x, y, width, height)
// material_value(1): (effective_scale, grid_strength, warmth, vignette_strength)

float4 material(MaterialInput input)
{
	const float4 vp = material_value(0);
	const float4 params = material_value(1);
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
		float3 col = base.rgb;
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
	return result;
}
