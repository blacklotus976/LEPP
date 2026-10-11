// This math creates a shifting fluid field (Plasma/Navier-Stokes approximation)
void main() {
    vec2 uv = UV0 * 2.0; // Scale the fluid
    float t = time * 0.2;

    // Create 4 overlapping waves to simulate "Stirring"
    float v1 = sin(uv.x + t);
    float v2 = sin(1.0 * (uv.x * sin(t/2.0) + uv.y * cos(t/3.0)) + t);
    float cx = uv.x + 0.5 * sin(t/5.0);
    float cy = uv.y + 0.5 * cos(t/3.0);
    float v3 = sin(sqrt(100.0 * (cx*cx + cy*cy) + 1.0) + t);

    float v = v1 + v2 + v3;

    // Use the math result to pick between your 4 colors
    vec3 finalCol;
    if (v < -0.5) finalCol = color1.rgb;
    else if (v < 0.5) finalCol = color2.rgb;
    else if (v < 1.5) finalCol = color3.rgb;
    else finalCol = color4.rgb;

    FRAGCOLOR = vec4(finalCol, 1.0);
}