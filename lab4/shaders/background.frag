#version 450
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;

void main() {
    // Старый комментарий к фотофону ЛР3.
    // Заполняем окно без растяжения фотографии.
    // Этот же градиент используется для перехода от дальнего края пола к фону.
    vec3 top = vec3(0.105, 0.145, 0.205);
    vec3 bottom = vec3(0.355, 0.400, 0.465);
    outColor = vec4(mix(top, bottom, smoothstep(0.0, 0.62, uv.y)), 1.0);
}
