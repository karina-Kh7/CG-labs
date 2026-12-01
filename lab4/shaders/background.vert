#version 450
layout(location = 0) out vec2 uv;

void main() {
    // Один треугольник закрывает весь экран, включая его дальний угол.
    const vec2 positions[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vec2 position = positions[gl_VertexIndex];
    gl_Position = vec4(position, 0.0, 1.0);
    // При перевёрнутом viewport верх экрана соответствует верхней строке JPEG (v = 0).
    // В студийном фоне координата v задаёт положение между верхним и нижним цветами градиента.
    uv = vec2(position.x + 1.0, 1.0 - position.y) * 0.5;
}
