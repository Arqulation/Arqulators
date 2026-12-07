#version 450
// A point one pixel big at pixel i of row ROW in a 4x2 target (i the vertex's index), its color read here in
// the vertex stage: word i of the storage buffer at binding 0 (RGBA8) with FROM 0, or texel i of the
// texture at binding 1 with FROM 1.
layout(constant_id = 0) const uint FROM = 0;
layout(constant_id = 1) const uint ROW = 0;
layout(set = 0, binding = 0) readonly buffer Colors {
	uint colors[];
};
layout(set = 0, binding = 1) uniform sampler2D picture;
layout(location = 0) flat out vec4 shade;

void main() {
	int i = gl_VertexIndex;
	shade = FROM == 0u ? unpackUnorm4x8(colors[i]) : texelFetch(picture, ivec2(i, 0), 0);
	gl_PointSize = 1.0;
	gl_Position = vec4((float(i) + 0.5) / 2.0 - 1.0, float(ROW) - 0.5, 0.0, 1.0);
}
