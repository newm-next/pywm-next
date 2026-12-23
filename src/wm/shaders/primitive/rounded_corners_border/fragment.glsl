precision mediump float;
uniform float params_float[11];
uniform float alpha;
varying vec2 v_texcoord;

uniform float width;
uniform float height;

/* Signed distance to a rounded rectangle, negative inside */
float rounded_rect(vec2 p, vec2 size, float radius){
    vec2 q = abs(p - 0.5*size) - 0.5*size + radius;
    return length(max(q, 0.)) + min(max(q.x, q.y), 0.) - radius;
}

void main() {
    float d = rounded_rect(v_texcoord * vec2(width, height), vec2(width, height), params_float[9]);
    float coverage = clamp(0.5 - d, 0., 1.) * clamp(d + params_float[10] + 0.5, 0., 1.);
    if(coverage <= 0.) discard;

		vec4 color1 = vec4(
				params_float[0],
				params_float[1],
				params_float[2],
				1.
				) * params_float[3] * alpha;

		vec4 color2 = vec4(
				params_float[4],
				params_float[5],
				params_float[6],
				1.
				) * params_float[7] * alpha;

		float angle = params_float[8];
		angle -= (360.0 * floor(angle / 360.0));
		angle *= 0.01745532925;
		vec2 direction = vec2(cos(angle), sin(angle));
		float gradient_factor = dot(v_texcoord - 0.5, direction) + 0.5;

		gl_FragColor = mix(color1, color2, gradient_factor) * coverage;
}

