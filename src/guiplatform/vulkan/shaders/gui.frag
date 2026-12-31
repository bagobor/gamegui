#version 450

layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_texCoord;
layout(location = 2) flat in vec2 v_sdf;

layout(set = 0, binding = 0) uniform sampler2D u_texture;

layout(location = 0) out vec4 o_color;

// The texture's alpha at uv, filtered bilinearly by hand: textures are
// sampled nearest unless the host asks for linear, and nearest would make a
// scaled field blocky.
float fieldAt(vec2 uv)
{
	ivec2 size = textureSize(u_texture, 0);
	vec2 p = uv * vec2(size) - 0.5;
	vec2 f = fract(p);
	ivec2 i = ivec2(floor(p));
	ivec2 hi = size - 1;
	float a = texelFetch(u_texture, clamp(i, ivec2(0), hi), 0).a;
	float b = texelFetch(u_texture, clamp(i + ivec2(1, 0), ivec2(0), hi), 0).a;
	float c = texelFetch(u_texture, clamp(i + ivec2(0, 1), ivec2(0), hi), 0).a;
	float d = texelFetch(u_texture, clamp(i + ivec2(1, 1), ivec2(0), hi), 0).a;
	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main()
{
	// See QuadInfo::packTileAxis in renderer.h.
	uvec2 bits = floatBitsToUint(v_sdf.xy);
	if ((bits.x >> 28) == 6u)
	{
		vec2 origin = vec2(bits & 0x3fffu);
		vec2 size = vec2((bits >> 14) & 0x3fffu) + 1.0;
		vec2 offset = clamp(fract(v_texCoord) * size, vec2(0.5), size - 0.5);
		o_color = v_color * textureLod(u_texture, (origin + offset) / vec2(textureSize(u_texture, 0)), 0.0);
	}
	else if (v_sdf.x > 0.0)
	{
		// distance field: cover above the edge, fading over the softness
		float soft = max(v_sdf.y, 1e-5);
		float a = smoothstep(v_sdf.x - soft, v_sdf.x + soft, fieldAt(v_texCoord));
		o_color = vec4(v_color.rgb, v_color.a * a);
	}
	else
		o_color = v_color * texture(u_texture, v_texCoord);
}
