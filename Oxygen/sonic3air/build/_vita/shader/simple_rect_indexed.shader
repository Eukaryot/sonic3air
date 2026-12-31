
## ----- Shared -------------------------------------------------------------------

uniform int2 Size;



## ----- Vertex -------------------------------------------------------------------

uniform float4 Transform;

void main(
	float2 position,
	float2 out LocalOffset : TEXCOORD0,
	float4 out gl_Position : POSITION
) {
	// Calculate local offset
	LocalOffset.x = position.x * float(Size.x);
	LocalOffset.y = position.y * float(Size.y);

	float2 pos = float2(Transform.x + position.x * Transform.z, Transform.y + position.y * Transform.w);
	gl_Position = float4(pos, 0.0, 1.0);
}



## ----- Fragment -----------------------------------------------------------------

uniform sampler2D MainTexture;
uniform sampler2D PaletteTexture;
#ifdef USE_TINT_COLOR
	uniform float4 TintColor;
	uniform float4 AddedColor;
#endif

float4 main(
	float2 LocalOffset : TEXCOORD0
) {
	float2 texel = (floor(LocalOffset) + 0.5) / float2(Size);

	// The texture has 8-bit indices, so only the first palette row is used; palette texture size is 256 x 4
	float paletteIndex = floor(tex2D(MainTexture, texel).x * 255.0 + 0.5);
	float4 color = tex2D(PaletteTexture, float2((paletteIndex + 0.5) / 256.0, 0.5 / 4.0));
#ifdef USE_TINT_COLOR
	color = float4(AddedColor.rgb, 0.0) + color * TintColor;
#endif
#ifdef ALPHA_TEST
	if (color.a < 0.01)
		discard;
#endif

	return color;
}



## ----- TECH ---------------------------------------------------------------------

technique Standard
{
	vs = Shared + Vertex;
	fs = Shared + Fragment;
	vertexattrib[0] = position;
}

technique TintColor : Standard
{
	define = USE_TINT_COLOR;
}

technique Standard_AlphaTest : Standard
{
	define = ALPHA_TEST;
}

technique TintColor_AlphaTest : Standard
{
	define = ALPHA_TEST;
	define = USE_TINT_COLOR;
}
