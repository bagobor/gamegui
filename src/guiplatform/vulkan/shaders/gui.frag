#version 450

layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_texCoord;
layout(location = 2) flat in vec4 v_sdf;
layout(location = 3) in vec4 v_screen;
layout(location = 4) in vec3 v_light;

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

// Glass UVs measure the distance from the flat centre in GUI units.
// Bend the view towards the centre at the rim and soften the scene behind it.
vec4 glass()
{
	float radius = -v_sdf.x;
	float len = length(v_texCoord);
	float d = radius - len;
	float shoulder = min(radius, 18.0 + 0.18 * radius);
	float t = clamp(1.0 - d / shoulder, 0.0, 1.0);
	// Snell's law for a rounded surface, air to glass (index 1.5).
	// Normalise tan(incident - transmitted) at grazing incidence.
	float cosI = 1.0 - t * t;
	float sinI = t * sqrt(1.0 + cosI);
	float sinT = (2.0 / 3.0) * sinI;
	float cosT = sqrt(1.0 - sinT * sinT);
	float tangent = (sinI * cosT - cosI * sinT) / (cosI * cosT + sinI * sinT);
	float bend = abs(v_sdf.y) * (0.5 + 0.5 * t) * ((2.0 / sqrt(5.0)) * tangent);
	vec2 n = v_texCoord / max(len, 0.001);
	vec2 uv = v_screen.xy - n * bend * v_screen.zw;
	vec3 rgb = vec3(0.0);
	if (v_sdf.z == 0.0)
		rgb = textureLod(u_texture, uv, 0.0).rgb;
	else if (v_sdf.y < 0.0)
	{
		// A rotated grid softens lettering without repeating its strokes.
		// Narrow the filter near the rim to keep the bend visible.
		int reach = 3 + int(max(v_sdf.z - 0.5, 0.0));
		vec2 stepUV = v_sdf.z * (2.25 / float(reach)) * (1.0 - 0.55 * t * t) * v_screen.zw;
		for (int y = -reach; y <= reach; ++y)
			for (int x = -reach; x <= reach; ++x)
			{
				vec2 offset = vec2(2.0 * x - 0.87 * y, 0.87 * x + 2.0 * y) * stepUV;
				rgb += textureLod(u_texture, uv + offset, 0.0).rgb;
			}
		float side = float(2 * reach + 1);
		rgb /= side * side;
	}
	else
	{
		vec2 a = v_sdf.z * min(3.0, radius * 0.25) * v_screen.zw;
		vec2 b = vec2(a.x, -a.y);
		rgb = 0.4 * textureLod(u_texture, uv, 0.0).rgb
			+ 0.15 * (textureLod(u_texture, uv + a, 0.0).rgb + textureLod(u_texture, uv - a, 0.0).rgb
			        + textureLod(u_texture, uv + b, 0.0).rgb + textureLod(u_texture, uv - b, 0.0).rgb);
	}
	// The pointer lights a short arc of the rim. A second light stays
	// in screen space so a pane sweeps through it even during a drag.
	float falloff = max(0.0, 1.0 - dot(v_light.xy, v_light.xy));
	float arc = v_light.y * n.x - v_light.x * n.y;
	float spot = falloff * falloff * (0.24 + 0.76 / (1.0 + 34.0 * arc * arc));
	float phase = fract(v_light.z - 0.055 * t * (n.x + 0.65 * n.y));
	float sweep = 1.0 - smoothstep(0.035, 0.27, abs(phase - 0.5));
	float gleam = v_sdf.w * t * t * (1.18 * spot + 0.38 * sweep);

	// Mirror the scene across the rounded edge. Soften along the
	// tangent and weight grazing angles more heavily (Schlick).
	float band = min(radius, 6.0);
	if (v_sdf.w > 0.0 && d < band)
	{
		vec2 mirrorUV = v_screen.xy + n * (1.5 * max(d, 0.0)) * v_screen.zw;
		vec2 along = vec2(-n.y, n.x) * v_screen.zw;
		float bias = 0.22 * falloff * falloff * clamp(4.0 * arc, -1.0, 1.0);
		vec3 reflected = 0.5 * textureLod(u_texture, mirrorUV, 0.0).rgb
			+ (0.25 + bias) * textureLod(u_texture, mirrorUV + along, 0.0).rgb
			+ (0.25 - bias) * textureLod(u_texture, mirrorUV - along, 0.0).rgb;
		// Blend towards the edge as the light passes. Both samples
		// stay within the same captured strip of the surrounding UI.
		vec2 edgeUV = v_screen.xy + n * max(d, 0.0) * v_screen.zw;
		reflected = mix(reflected, textureLod(u_texture, edgeUV, 0.0).rgb, 0.58 * spot + 0.28 * sweep);
		float fresnel = 0.04 + 0.96 * pow(1.0 - cosI, 5.0);
		float weight = v_sdf.w * (0.5 + 0.5 * fresnel) * (1.0 - smoothstep(0.0, band, d));
		rgb += weight * (reflected - rgb * (0.15 + 0.85 * reflected));
	}
	// Directional glints define the silhouette even on a flat scene.
	float rim = 1.0 - smoothstep(0.0, 1.4, d);
	float axis = 0.5 * n.x + 0.8660254 * n.y;
	float facing = axis * axis;
	float lobe = facing * facing;
	float grazing = t * t * t * t;
	float shine = min(1.0, rim * (0.16 + 0.78 * lobe) + grazing * (0.07 + 0.14 * facing) + gleam);
	float shade = 1.0 - 0.32 * rim * (1.0 - facing);
	return v_color * vec4(mix(rgb * shade, vec3(1.0), shine), smoothstep(-0.5, 0.5, d));
}

void main()
{
	if (v_sdf.x > 0.0)
	{
		// distance field: cover above the edge, fading over the softness
		float soft = max(v_sdf.y, 1e-5);
		float a = smoothstep(v_sdf.x - soft, v_sdf.x + soft, fieldAt(v_texCoord));
		o_color = vec4(v_color.rgb, v_color.a * a);
	}
	else if (v_sdf.x < 0.0)
		o_color = glass();
	else
		o_color = v_color * texture(u_texture, v_texCoord);
}
