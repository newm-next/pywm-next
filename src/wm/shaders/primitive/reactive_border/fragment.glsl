#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif

/*
 * rounded_corners_border which lights up close to a point (i.e. the cursor), with a glow around it
 *
 * 0-10: as for rounded_corners_border
 * 11: space around the border for the glow, part of the box
 * 12, 13: the point, relative to the box
 * 14: distance at which nothing is left of it
 * 15: strength
 */
uniform float params_float[16];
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
    float margin = params_float[11];
    vec2 size = vec2(width, height) - 2.*margin;
    vec2 p = v_texcoord * vec2(width, height) - margin;
    float d = rounded_rect(p, size, params_float[9]);

    float light = clamp(1. - distance(p + margin, vec2(params_float[12], params_float[13])) / params_float[14], 0., 1.);
    light = light * light * (3. - 2.*light) * params_float[15];

    /* It only grows to the outside, not over the contents of the window */
    float inner = clamp(d + params_float[10] + 0.5, 0., 1.);
    float line = clamp(0.5 + min(light, 1.5) * params_float[10] * 0.75 - d, 0., 1.) * inner;
    float fade = clamp(1. - max(d, 0.) / max(margin, 1.), 0., 1.);
    float glow = clamp(0.6 * light, 0., 1.) * fade * fade * fade * inner;
    float coverage = max(line, glow);
    if(coverage <= 0.) discard;

    float angle = params_float[8];
    angle -= (360.0 * floor(angle / 360.0));
    angle *= 0.01745532925;
    float gradient_factor = dot(p / size - 0.5, vec2(cos(angle), sin(angle))) + 0.5;

    vec4 color1 = vec4(params_float[0], params_float[1], params_float[2], 1.) * params_float[3];
    vec4 color2 = vec4(params_float[4], params_float[5], params_float[6], 1.) * params_float[7];
    vec4 color = mix(color1, color2, gradient_factor);

    /* More opaque if it is not, and brighter */
    color = mix(color, color / max(color.a, 0.01), clamp(light, 0., 1.));
    color.rgb = mix(color.rgb, vec3(color.a), clamp(0.55 * light, 0., 0.9) * line);

    gl_FragColor = color * coverage * alpha;
}
