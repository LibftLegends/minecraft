#version 330 core
uniform vec2 u_sky_size;
// Camera axes in world space and the half-extent of the view plane.
uniform vec3 u_cam_right;
uniform vec3 u_cam_up;
uniform vec3 u_cam_forward;
uniform vec2 u_tan_extent;
uniform vec3 u_sun_dir;
uniform vec3 u_zenith_color;
uniform vec3 u_horizon_color;
uniform float u_daylight;
uniform float u_twilight;
out vec4 frag_color;

float hash31(vec3 p)
{
    p = fract(p * vec3(443.897, 441.423, 437.195));
    p += dot(p, p.yzx + 19.19);
    return fract((p.x + p.y) * p.z);
}

void main()
{
    vec2 ndc = gl_FragCoord.xy / u_sky_size * 2.0 - 1.0;
    vec3 dir = normalize(u_cam_forward + u_cam_right * (ndc.x * u_tan_extent.x)
        + u_cam_up * (ndc.y * u_tan_extent.y));

    // Gradient: horizon colour at eye level rising to the zenith colour.
    float height = dir.y;
    float rise = pow(clamp(height, 0.0, 1.0), 0.55);
    vec3 color = mix(u_horizon_color, u_zenith_color, rise);
    color = mix(color, u_horizon_color * 0.75, clamp(-height * 3.0, 0.0, 1.0));

    // Warm glow around the sun while it is low.
    float toward_sun = max(dot(dir, u_sun_dir), 0.0);
    color += vec3(1.0, 0.55, 0.25) * pow(toward_sun, 6.0) * 0.45 * u_twilight;

    // Sun: a bright disc with a soft halo, only above the horizon.
    float sun_disc = smoothstep(0.9990, 0.9996, dot(dir, u_sun_dir));
    float sun_halo = pow(toward_sun, 220.0) * 0.5;
    color += vec3(1.0, 0.94, 0.78) * (sun_disc + sun_halo)
        * clamp(u_sun_dir.y * 6.0 + 1.0, 0.0, 1.0) * smoothstep(-0.06, 0.0, height);

    // Moon opposite the sun, and stars once the sun is down.
    float night = 1.0 - u_daylight;
    float moon_disc = smoothstep(0.9994, 0.9998, dot(dir, -u_sun_dir));
    color = mix(color, vec3(0.88, 0.9, 0.96), moon_disc * night);
    vec3 cell = floor(dir * 140.0);
    float star = step(0.9965, hash31(cell)) * smoothstep(0.0, 0.15, height);
    color += vec3(0.9, 0.92, 1.0) * star * night * night;

    frag_color = vec4(color, 1.0);
}
