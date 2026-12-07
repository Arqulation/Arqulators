#version 450
// The color reads.vert read for the point.
layout(location = 0) flat in vec4 shade;
layout(location = 0) out vec4 color;

void main() {
	color = shade;
}
