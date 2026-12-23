
precision mediump float;

/*
 * Color (4), then in logical pixels: blur, offset x, offset y
 *
 * The box is the one of the window, moved by the offset and enlarged by blur in every direction.
 * What is below the window itself is left out, it might be transparent.
 */
uniform float params_float[7];
uniform float alpha;
varying vec2 v_texcoord;

uniform float width;
uniform float height;
uniform float cornerradius;
uniform float scale;

/* Signed distance to a rounded rectangle, negative inside */
float rounded_rect(vec2 p, vec2 size, float radius){
    vec2 q = abs(p - 0.5*size) - 0.5*size + radius;
    return length(max(q, 0.)) + min(max(q.x, q.y), 0.) - radius;
}

void main() {
    float blur = max(params_float[4] * scale, 1.);
    vec2 offset = vec2(params_float[5], params_float[6]) * scale;
    vec2 size = vec2(width, height) - 2.*blur;
    vec2 p = v_texcoord * vec2(width, height) - blur;

    float outside = clamp(rounded_rect(p + offset, size, cornerradius) + 1.5, 0., 1.);
    if(outside <= 0.) discard;

    /* Half transparent at the edge, close to a gaussian */
    float strength = 1. - smoothstep(-blur, blur, rounded_rect(p, size, cornerradius));

    gl_FragColor = vec4(vec3(params_float[0], params_float[1], params_float[2]), 1.) * params_float[3] * strength * outside * alpha;
}
