#version 450
// Draws the picture's rectangle (in clip space) showing the uv part of its image, from four vertices
// with no vertex buffer. turn is the cosine and sine of its counterclockwise turn, by quarters.
layout(location = 0) out vec2 at;
layout(push_constant) uniform Constants {
	vec4 rect, uv, turn;
} constants;

void main() {
	vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
	vec2 from = corner - 0.5;
	vec2 turned = vec2(constants.turn.x * from.x - constants.turn.y * from.y, constants.turn.y * from.x + constants.turn.x * from.y) + 0.5;
	at = mix(constants.uv.xy, constants.uv.zw, turned);
	gl_Position = vec4(mix(constants.rect.xy, constants.rect.zw, corner), 0.0, 1.0);
}
