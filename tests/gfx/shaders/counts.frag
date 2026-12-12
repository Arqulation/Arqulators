#version 450
// Reads both of the pass's targets where it draws. It adds the shade to target 0, as fetch.frag does, and
// makes the count in target 1, an R32UI target, three times itself plus one. Both come out right only if
// each primitive reads what the ones before it left in each target. With OVERWRITE it reads neither, and
// writes the shade and a count of 7.
layout(constant_id = 0) const bool OVERWRITE = false;
layout(input_attachment_index = 0, set = 0, binding = 0) uniform subpassInput target;
layout(input_attachment_index = 1, set = 0, binding = 1) uniform usubpassInput count;
layout(location = 0) in vec4 shade;
layout(location = 0) out vec4 color;
layout(location = 1) out uint counted;

void main() {
	if (OVERWRITE) {
		color = shade;
		counted = 7u;
		return;
	}
	vec4 under = subpassLoad(target);
	color = vec4(under.rgb + shade.rgb, under.a);
	counted = subpassLoad(count).r * 3u + 1u;
}
