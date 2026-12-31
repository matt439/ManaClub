// Cross-backend Handheld LCD pixel post-effect for ManaClub.
// Included inside Labrador's post_frame.hlsli wrapper.
// material_value(0): viewport rect in output pixels (x, y, width, height)
// material_value(1): (integer_scale, grid_strength, warmth, vignette_strength)

float4 material(MaterialInput input)
{
	const float4 vp = material_value(0);
	const float4 params = material_value(1);
	const float2 px = input.output_pixel;
	const float4 base = scene_point(input.uv);

	if (vp.z <= 0.0 || vp.w <= 0.0 ||
		px.x < vp.x || px.y < vp.y ||
		px.x >= vp.x + vp.z || px.y >= vp.y + vp.w)
	{
		return base;
	}

	const float scale = max(1.0, params.x);
	const float grid_strength = saturate(params.y);
	const float warmth = saturate(params.z);
	const float vignette_strength = saturate(params.w);

	// Sub-pixel position inside each virtual 288x512 logical pixel cell.
	const float2 local = (px - vp.xy) / scale;
	const float2 cell = frac(local);

	float grid = 1.0;
	if (scale >= 2.0)
	{
		const float edge_x = smoothstep(0.0, 0.14, cell.x) * (1.0 - smoothstep(0.86, 1.0, cell.x));
		const float edge_y = smoothstep(0.0, 0.14, cell.y) * (1.0 - smoothstep(0.86, 1.0, cell.y));
		const float mask = 0.72 + 0.28 * (edge_x * edge_y);
		grid = lerp(1.0, mask, grid_strength);
	}

	// Warm backlit handheld colour balance (gentle, preserves pixel contrast).
	float3 col = base.rgb;
	const float3 warm_tint = float3(
		col.r * 1.03 + col.g * 0.02,
		col.g * 1.02 + col.r * 0.01,
		col.b * 0.94 + col.g * 0.02);
	col = lerp(col, warm_tint, warmth);
	col *= grid;

	// Soft edge bezel vignette across the portrait viewport.
	const float2 uv_local = (px - vp.xy) / vp.zw;
	const float2 centered = uv_local * 2.0 - 1.0;
	const float edge_dist = dot(centered, centered);
	const float vig = 1.0 - vignette_strength * saturate((edge_dist - 0.55) * 0.65);
	col *= vig;

	return float4(saturate(col), base.a);
}
