#extension GL_OES_EGL_image_external : require
precision mediump float;

varying vec2 v_texcoord;
uniform samplerExternalOES texture0;
uniform float alpha;

uniform float offset_x;
uniform float offset_y;
uniform float scale_x;
uniform float scale_y;
uniform float width;
uniform float height;

uniform float padding_l;
uniform float padding_t;
uniform float padding_r;
uniform float padding_b;
uniform float cornerradius;
uniform float lock_perc;

void main() {
    float x = (v_texcoord.x - offset_x)*scale_x;
    float y = (v_texcoord.y - offset_y)*scale_y;

    if(x < padding_l) discard;
    if(y < padding_t) discard;
    if(x > width - padding_r) discard;
    if(y > height - padding_b) discard;
    /* Antialiased corners */
    float coverage = 1.;
    if(cornerradius > 0.){
        vec2 corner = vec2(
            max(cornerradius + padding_l - x, x - (width - cornerradius - padding_r)),
            max(cornerradius + padding_t - y, y - (height - cornerradius - padding_b)));
        if(corner.x > 0. && corner.y > 0.){
            coverage = clamp(cornerradius - length(corner) + 0.5, 0., 1.);
            if(coverage <= 0.) discard;
        }
    }

    if(lock_perc > 0.0001){
        float r = sqrt((v_texcoord.x - 0.5) * (v_texcoord.x - 0.5) + 
                (v_texcoord.y - 0.5) * (v_texcoord.y - 0.5));
        float a = atan(v_texcoord.y - 0.5, v_texcoord.x - 0.5);
        gl_FragColor = texture2D(texture0, vec2(0.5 + r*cos(a + lock_perc * 10.0 * 
                        (0.5 - r)), 0.5 + r*sin(a + lock_perc * 10.0 * (0.5 - r)))) * alpha * coverage;
    }else{
        gl_FragColor = texture2D(texture0, v_texcoord) * alpha * coverage;
    }
};
