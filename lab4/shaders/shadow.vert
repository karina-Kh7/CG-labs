#version 450

layout(location = 0) in vec3 inPosition;

// Этот блок начинается с тех же двух матриц, что SceneUniform в C++ и Scene в основном шейдере.
layout(std140, set = 0, binding = 0) uniform Scene {
    // Матрица камеры сохраняет расположение полей в UBO. В этом проходе используется матрица света.
    mat4 viewProjection;
    mat4 lightViewProjection;
} scene;

layout(std140, set = 1, binding = 0) uniform Model {
    mat4 model;
} material;

void main() {
    // Сначала переводим вершину из локальных координат модели в координаты всей сцены.
    vec4 worldPosition = material.model * vec4(inPosition, 1.0);
    // Проецируем вершину со стороны солнца. Ближайшую глубину по каждому направлению запишет GPU.
    gl_Position = scene.lightViewProjection * worldPosition;
}
