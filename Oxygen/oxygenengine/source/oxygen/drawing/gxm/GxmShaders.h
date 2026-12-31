/*
*	Part of the Oxygen Engine / Sonic 3 A.I.R. software distribution.
*	Copyright (C) 2017-2026 by Eukaryot
*
*	Published under the GNU GPLv3 open source software license, see license.txt
*	or https://www.gnu.org/licenses/gpl-3.0.en.html
*/

#pragma once

// Cg shader sources for the GXM drawer and renderer
//  -> Common varyings: tex = texture coordinates and an additional value; tint = tint color; add = added color, with an additional value in w

namespace gxmshaders
{
	static const char* VERTEX = R"(
void main(float3 aPos, float3 aTex, float4 aTint, float4 aAdd,
	out float4 oPos : POSITION, out float3 oTex : TEXCOORD0, out float4 oTint : TEXCOORD1, out float4 oAdd : TEXCOORD2,
	out float2 oTint2 : TEXCOORD3, out float2 oAdd2 : TEXCOORD4)
{
	oPos = float4(aPos, 1.0);
	oTex = aTex;
	oTint = aTint;
	oAdd = aAdd;
	// Upscalers use tint and add for the positions of four neighbors; separate interpolators allow for fetching these pixels before the fragment shader even starts
	oTint2 = aTint.zw;
	oAdd2 = aAdd.zw;
}
)";

	static const char* COLOR = R"(
float4 main(float4 tint : TEXCOORD1) : COLOR
{
	return tint;
}
)";

	static const char* TEXTURED = R"(
uniform sampler2D tex0 : TEXUNIT0;
float4 main(float3 tex : TEXCOORD0, float4 tint : TEXCOORD1, float4 add : TEXCOORD2) : COLOR
{
	float4 color = tex2D(tex0, tex.xy) * tint;
	color.rgb += add.rgb;
#ifdef DISCARD
	if (color.a < 0.01) discard;
#endif
	return color;
}
)";

	// tex.z = row in palette texture; add.w = palette offset
	static const char* INDEXED = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform sampler2D tex1 : TEXUNIT1;
float4 main(float3 tex : TEXCOORD0, float4 tint : TEXCOORD1, float4 add : TEXCOORD2) : COLOR
{
	float index = floor(tex2D(tex0, tex.xy).r * 255.0 + 0.5) + floor(add.w + 0.5);
	float4 color = tex2D(tex1, float2((index + 0.5) / 512.0, tex.z)) * tint;
	color.rgb += add.rgb;
#ifdef DISCARD
	if (color.a < 0.01) discard;
#endif
	return color;
}
)";

	// tex.xy = position inside the pattern atlas; tex.z = row in palette texture; add.w = palette offset
	static const char* PATTERN = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform sampler2D tex1 : TEXUNIT1;
float4 main(float3 tex : TEXCOORD0, float4 tint : TEXCOORD1, float4 add : TEXCOORD2) : COLOR
{
	float index = tex2D(tex0, tex.xy).r * 255.0 + add.w;
	float4 color = tex2D(tex1, float2((index + 0.5) / 512.0, tex.z)) * tint;
	color.rgb += add.rgb;
#ifdef DISCARD
	if (color.a < 0.01) discard;
#endif
	return color;
}
)";

	// tex0 = plane content with an 8-bit value per pixel (color index + 0x40 for priority patterns); tex.xy = position inside the plane incl. scrolling, with 1.0 being its size
	//  tex.z = row in palette texture; add.w = palette offset, depending on the priority flag; add.x = screen position x incl. bias for vertical scrolling; add.y = 1 / plane height
	static const char* PLANE = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform sampler2D tex1 : TEXUNIT1;
#ifdef VSCROLL
uniform sampler2D tex2 : TEXUNIT2;
#endif
float4 main(float3 tex : TEXCOORD0, float4 add : TEXCOORD2) : COLOR
{
	float2 uv = tex.xy;
#ifdef VSCROLL
	float2 scroll = tex2D(tex2, float2(floor(add.x / 16.0) / 32.0 + 1.0 / 64.0, 0.5)).rg;
	uv.y += (scroll.x + scroll.y * 256.0) * 255.0 * add.y;
#endif
	float index = tex2D(tex0, uv).r * 255.0 + add.w;
	float4 color = tex2D(tex1, float2((index + 0.5) / 256.0, tex.z));
#ifdef DISCARD
	if (color.a < 0.01) discard;
#endif
	return color;
}
)";

	// tint = blur kernel; add.xy = texel size
	static const char* BLUR = R"(
uniform sampler2D tex0 : TEXUNIT0;
float4 main(float3 tex : TEXCOORD0, float4 kernel : TEXCOORD1, float4 add : TEXCOORD2) : COLOR
{
	float2 d = add.xy;
	float3 corners = tex2D(tex0, tex.xy - d).rgb + tex2D(tex0, tex.xy + d).rgb + tex2D(tex0, tex.xy + float2(d.x, -d.y)).rgb + tex2D(tex0, tex.xy + float2(-d.x, d.y)).rgb;
	float3 vertical = tex2D(tex0, tex.xy - float2(0.0, d.y)).rgb + tex2D(tex0, tex.xy + float2(0.0, d.y)).rgb;
	float3 horizontal = tex2D(tex0, tex.xy - float2(d.x, 0.0)).rgb + tex2D(tex0, tex.xy + float2(d.x, 0.0)).rgb;
	return float4(tex2D(tex0, tex.xy).rgb * kernel.x + horizontal * kernel.y + vertical * kernel.z + corners * kernel.w, 1.0);
}
)";

	// params[0] = game resolution, 1 / game resolution; params[1].x = pixel factor; params[1].y = scanlines intensity
	static const char* UPSCALE_SOFT = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform float4 params[2];
float4 main(float3 tex : TEXCOORD0) : COLOR
{
	float2 pos = tex.xy * params[0].xy;
	float2 base = floor(pos + 0.5);
	float2 fraction = pos - base;
	float2 uv = (base + clamp(fraction * params[1].x, -0.5, 0.5)) * params[0].zw;
	float3 color = tex2D(tex0, uv).rgb;
#ifdef SCANLINES
	color *= 1.0 - (0.5 - abs(fraction.y)) * params[1].y;
#endif
	return float4(color, 1.0);
}
)";

	// Same for the sharpest variant, where only the nearest pixel is needed; its position does not get calculated here, so that the GPU can fetch it in advance
	static const char* UPSCALE_SHARP_SCANLINES = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform float4 params[2];
half4 main(float3 tex : TEXCOORD0) : COLOR
{
	half factor = half(1.0 - abs(frac(tex.y * params[0].y) - 0.5) * params[1].y);
	return half4(tex2D<half4>(tex0, tex.xy).rgb * factor, 1.0h);
}
)";

	// HQx upscaler, in three passes
	//  -> This is based on the "upscaler_hqx.shader", see there for copyright and license info
	//  -> The original compares all colors again and again for each screen pixel; here, each pair of neighboring game pixels is compared only once
	//  -> First pass: Output is 1 where a pixel differs from its neighbor to the right / below / bottom right / bottom left
	static const char* UPSCALE_HQX_MAP = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform float4 params[2];
float3 getYUV(float2 uv)
{
	float3 c = tex2D(tex0, uv).rgb;
	return float3(dot(c, float3(0.299, 0.587, 0.114)), dot(c, float3(-0.169, -0.331, 0.5)), dot(c, float3(0.5, -0.419, -0.081)));
}
float differs(float3 a, float3 b)
{
	float3 d = step(float3(48.0, 7.0, 6.0) / 255.0, abs(a - b) - 0.00001);
	return max(d.x, max(d.y, d.z));
}
float4 main(float3 tex : TEXCOORD0, float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD3, float2 uv3 : TEXCOORD2, float2 uv4 : TEXCOORD4) : COLOR
{
	float3 center = getYUV(tex.xy);
	return float4(differs(center, getYUV(uv1)), differs(center, getYUV(uv2)), differs(center, getYUV(uv3)), differs(center, getYUV(uv4)));
}
)";

	// Second pass: Combine the comparisons to the pattern to look up; tex0 = output of the first pass
	static const char* UPSCALE_HQX_PASS0 = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform float4 params[2];
float4 main(float3 tex : TEXCOORD0) : COLOR
{
	float2 p = params[0].zw;
	float4 A = tex2D(tex0, tex.xy - p);
	float4 B = tex2D(tex0, tex.xy - float2(0.0, p.y));
	float4 C = tex2D(tex0, tex.xy + float2(p.x, -p.y));
	float4 D = tex2D(tex0, tex.xy - float2(p.x, 0.0));
	float4 E = tex2D(tex0, tex.xy);
	float4 F = tex2D(tex0, tex.xy + float2(p.x, 0.0));
	float pattern = dot(float4(A.z, B.y, C.w, D.x), float4(1.0, 2.0, 4.0, 8.0)) + dot(E.xwyz, float4(16.0, 32.0, 64.0, 128.0));
	float crossing = dot(float4(B.w, B.z, D.z, F.w), float4(1.0, 2.0, 4.0, 8.0));
	return float4(pattern / 255.0, crossing / 255.0, 0.0, 1.0);
}
)";

	// Third pass; tex0 = output of second pass, tex1 = game screen, tex2 = lookup table (see "getLookupTexture")
	static const char* UPSCALE_HQX_PASS1 = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform sampler2D tex1 : TEXUNIT1;
uniform sampler2D tex2 : TEXUNIT2;
uniform float4 params[2];
float4 main(float3 tex : TEXCOORD0) : COLOR
{
	float2 fp = frac(tex.xy * params[0].xy);
	float2 d = params[0].zw * sign(fp - 0.5);
	float2 info = tex2D(tex0, tex.xy).yx * float2(255.0 / 16.0, 255.0 / 256.0);
	float2 sub = floor(fp * SCALE);
	float2 lookup = info + float2((sub.x + sub.y * SCALE + 0.5) / (16.0 * SCALE * SCALE), 0.5 / 256.0);
	half4 weights = tex2D<half4>(tex2, lookup) * 1.0625h;
	half3 color = tex2D<half4>(tex1, tex.xy).rgb * weights.x;
	color += tex2D<half4>(tex1, tex.xy + d).rgb * weights.y;
	color += tex2D<half4>(tex1, tex.xy + float2(d.x, 0.0)).rgb * weights.z;
	color += tex2D<half4>(tex1, tex.xy + float2(0.0, d.y)).rgb * weights.w;
	return float4(color, 1.0);
}
)";

	// xBRZ upscaler, in five passes
	//  -> This is based on the "upscaler_xbrz-freescale-pass0.shader" and "upscaler_xbrz-freescale-pass1.shader", see there for copyright and license info
	//  -> The original does everything for each pixel (or even each screen pixel) on its own; here, all intermediate results used by multiple pixels are calculated only once
	//  -> Note that there's a fixed cost of about 0.5 ms for each pass on the Vita's GPU, so it's not a good idea to split this up any further
	//  -> First pass: Transform colors so that the distance between them is just the length of their difference
	static const char* UPSCALE_XBRZ_COLORS = R"(
uniform sampler2D tex0 : TEXUNIT0;
half4 main(float3 tex : TEXCOORD0) : COLOR
{
	float3 c = tex2D(tex0, tex.xy).rgb;
	float y = dot(c, float3(0.2627, 0.6780, 0.0593));
	return half4(half3(float3(y, (c.b - y) * 0.531519, (c.r - y) * 0.678150)), 1.0h);
}
)";

	// Second pass: Color distances between each pixel and four others, which are either neighbors (right / below / bottom right / bottom left) or a knight's move away
	static const char* UPSCALE_XBRZ_MAP = R"(
uniform sampler2D tex0 : TEXUNIT0;
half4 main(float3 tex : TEXCOORD0, float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD3, float2 uv3 : TEXCOORD2, float2 uv4 : TEXCOORD4) : COLOR
{
	float3 center = tex2D(tex0, tex.xy).rgb;
	return half4(float4(length(center - tex2D(tex0, uv1).rgb), length(center - tex2D(tex0, uv2).rgb), length(center - tex2D(tex0, uv3).rgb), length(center - tex2D(tex0, uv4).rgb)));
}
)";

	// Third pass: For each point where four pixels meet, find out which of them need their corner to be blended there, and how; tex0 = output of second pass
	//  -> It's always only two pixels in diagonal direction that can be blended at such a point, namely either top left + bottom right, or top right + bottom left
	//  -> Output is a value for each of the pixels at top left, top right, bottom left, bottom right
	//     This is one of 11 states (see "getBlendTexture"), plus 16 and / or 32 if there can't be a line in case the next corner of that pixel is blended as well, in one direction or the other
	static const char* UPSCALE_XBRZ_CORNERS = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform float4 params[2];
// Neighbors are in the upper half, knight's moves in the lower half
// Access with explicit level, as everything else is a lot slower inside of a branch
#define M(x, y) tex2Dlod(tex0, float4(tex.xy + params[0].zw * float2(x, y), 0.0, 0.0))
#define K(x, y) tex2Dlod(tex0, float4(tex.xy + (params[0].zw * float2(x, y) + float2(0.0, 0.5)), 0.0, 0.0))
// Note that using a scalar as first parameter for "step" gives wrong results
#define VEC(x) float2(x, x)
#define VEC4(x) float4(x, x, x, x)
#define DIFFERENT(d) step(VEC(0.0005), d)
#define NOT_SIMILAR(d) step(VEC(30.0 / 255.0), d)
float4 main(float3 tex : TEXCOORD0, float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD3, float2 uv3 : TEXCOORD2, float2 uv4 : TEXCOORD4) : COLOR
{
	float2 p = params[0].zw;
	float4 E = tex2D(tex0, tex.xy);
	float4 F = tex2D(tex0, uv1);
	float4 H = tex2D(tex0, uv2);
	float4 C = tex2D(tex0, uv3);
	float4 I = tex2D(tex0, uv4);
	float4 R = tex2D(tex0, tex.xy + float2(2.0 * p.x, 0.0));
	float4 L = tex2D(tex0, tex.xy - float2(p.x, 0.0));
	float4 U = tex2D(tex0, tex.xy - float2(0.0, p.y));
	float across = E.w + C.w + I.w + R.w + F.w * 4.0;
	float along = L.z + H.z + U.z + F.z + E.z * 4.0;
	float4 different = step(VEC4(0.0005), float4(E.x, E.y, F.y, H.x));
	bool first = (across < along);
	float2 blend = first ? different.xz * different.yw : different.xy * different.zw;
	float4 result = float4(0.0, 0.0, 0.0, 0.0);
	// Most points have nothing to blend
	if (across != along && blend.x + blend.y > 0.5)
	{
		// Everything here is for both pixels at once; "next" and "previous" refer to that pixel's other corners in clockwise direction
		float down2 = M(0.0, 2.0).x;
		float4 own, others, line2, next, previous;
		float2 knight1, knight2, pick;
		float diag;
		if (first)
		{
			diag = E.z;
			own = float4(F.y, E.y, H.x, E.x);
			others = float4(M(-1.0, 1.0).x, F.x, C.y, H.y);
			next = float4(E.w, R.w, L.y, R.y);
			previous = float4(C.w, I.w, U.x, down2);
			knight1 = float2(K(-1.0, 1.0).z, K(0.0, 1.0).z);
			knight2 = float2(K(1.0, -1.0).w, K(1.0, 0.0).w);
			pick = step(float2(E.x, F.y), float2(E.y, H.x));
		}
		else
		{
			float2 center = K(0.0, 0.0).xy;
			diag = F.w;
			own = float4(H.x, E.x, E.y, F.y);
			others = float4(U.y, I.y, I.x, L.x);
			next = float4(U.z, H.z, U.x, down2);
			previous = float4(F.z, L.z, R.y, L.y);
			knight1 = float2(K(0.0, -1.0).y, center.y);
			knight2 = float2(center.x, K(-1.0, 0.0).x);
			pick = step(float2(E.x, E.y), float2(F.y, H.x));
		}
		float notDominant = step(max(across, along), min(across, along) * 3.6);
		float isDifferent = (diag < 30.0 / 255.0) ? 0.0 : notDominant;
		float4 checks = max(own, others);
		float2 noLine = isDifferent * (1.0 - NOT_SIMILAR(max(checks.xy, checks.zw)));
		float4 lines = step(float4(knight1, knight2) * 2.2, float4(knight2, knight1)) * step(VEC4(0.0005), min(float4(next.xy, previous.xy), float4(next.zw, previous.zw)));
		float2 state = 1.0 + (1.0 - noLine) * (1.0 + lines.xy + lines.zw * 2.0) + pick * 5.0;
		float4 blocked = step(VEC4(30.0 / 255.0), float4(next.xy, previous.xy));
		state += notDominant * (blocked.xy * 16.0 + blocked.zw * 32.0);
		state *= blend / 255.0;
		result = first ? float4(state.x, 0.0, 0.0, state.y) : float4(0.0, state.x, state.y, 0.0);
	}
	return result;
}
)";

	// Fourth pass: Get the final states for all four corners of a pixel at once, with xyzw = top left, top right, bottom right, bottom left; tex0 = output of third pass
	//  -> Output is the position inside the texture created in "getBlendTexture"
	static const char* UPSCALE_XBRZ_PASS0 = R"(
uniform sampler2D tex0 : TEXUNIT0;
#define VEC(x) float4(x, x, x, x)
float4 main(float3 tex : TEXCOORD0, float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD3, float2 uv3 : TEXCOORD2, float2 uv4 : TEXCOORD4) : COLOR
{
	float4 state = float4(tex2D(tex0, uv1).w, tex2D(tex0, uv2).z, tex2D(tex0, tex.xy).x, tex2D(tex0, uv3).y) * 255.0;
	float4 checkNext = step(VEC(31.5), state);
	state -= checkNext * 32.0;
	float4 checkPrevious = step(VEC(15.5), state);
	state -= checkPrevious * 16.0;
	float4 blend = step(VEC(0.5), state);
	float4 noLine = max(checkPrevious * blend.wxyz, checkNext * blend.yzwx);
	state = lerp(state, blend + step(VEC(5.5), state) * 5.0, noLine);
	return float4((state.xz * 11.0 + state.yw) / 255.0, 0.0, 1.0);
}
)";

	// Last pass: tex0 = output of previous pass, tex1 = game screen, tex2 = blend weights
	static const char* UPSCALE_XBRZ_PASS1 = R"(
uniform sampler2D tex0 : TEXUNIT0;
uniform sampler2D tex1 : TEXUNIT1;
uniform sampler2D tex2 : TEXUNIT2;
uniform float4 params[2];
half4 main(float3 tex : TEXCOORD0, float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD3, float2 uv3 : TEXCOORD2, float2 uv4 : TEXCOORD4) : COLOR
{
	float2 lookup = tex2D(tex0, tex.xy).xy * (255.0 * params[1].x) + frac(tex.xy * params[0].xy) * params[1].y + params[1].z;
	half4 weights = tex2D<half4>(tex2, lookup);
	half3 color = tex2D<half4>(tex1, tex.xy).rgb;
	half3 result = color * (1.0h - dot(weights, half4(1.0h, 1.0h, 1.0h, 1.0h)));
	result += tex2D<half4>(tex1, uv1).rgb * weights.x;
	result += tex2D<half4>(tex1, uv2).rgb * weights.y;
	result += tex2D<half4>(tex1, uv3).rgb * weights.z;
	result += tex2D<half4>(tex1, uv4).rgb * weights.w;
	return half4(result, 1.0h);
}
)";
}
