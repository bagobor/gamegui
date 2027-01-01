#version 450

// Positions arrive in GUI units with the origin top left; the viewport size
// turns them into Vulkan clip space, whose y axis points down. Colours are
// packed ARGB words, so the normalised bytes read b, g, r, a.

layout(location = 0) in vec2 a_position;
layout(location = 1) in vec2 a_texCoord;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec2 a_sdf;     // positive edge for fields, negative radius for glass

layout(push_constant) uniform PushConstants {
	vec2 viewportSize;
	float glassBlur;
	float glassReflection;
	vec2 glassPointer;
	float invLightRadius;
} pc;

layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_texCoord;
layout(location = 2) flat out vec4 v_sdf;
layout(location = 3) out vec4 v_screen;
layout(location = 4) out vec3 v_light;

void main()
{
	gl_Position = vec4(
		2.0 * a_position.x / pc.viewportSize.x - 1.0,
		2.0 * a_position.y / pc.viewportSize.y - 1.0,
		0.5,
		1.0);
	v_color = a_color.bgra;
	v_texCoord = a_texCoord;
	v_sdf = vec4(a_sdf, pc.glassBlur, pc.glassReflection);
	v_screen = vec4(a_position / pc.viewportSize, 1.0 / pc.viewportSize);
	v_light = vec3((pc.glassPointer - a_position) * pc.invLightRadius, dot(a_position, vec2(1.0, 0.65)) / 390.0);
}
