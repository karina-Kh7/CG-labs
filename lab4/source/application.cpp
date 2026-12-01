#include "application.hpp"
#include "gpu_resources.hpp"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cfloat>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>
namespace application {
    namespace {

        // 1. Простая математика для матриц 4x4
        struct Mat4 {
            float m[16]{};
        };
        // Создаёт единичную матрицу 4x4 — основу для остальных преобразований.
        Mat4 identity() {
            Mat4 result{};
            for (int i = 0; i < 4; ++i)
                result.m[i * 5] = 1.0f;
            return result;
        }
        // Перемножает две матрицы 4x4, чтобы объединять несколько преобразований в одно.
        Mat4 multiply(const Mat4& a, const Mat4& b) {
            Mat4 result{};
            for (int column = 0; column < 4; ++column)
                for (int row = 0; row < 4; ++row)
                    for (int k = 0; k < 4; ++k)
                        result.m[column * 4 + row] +=
                        a.m[k * 4 + row] * b.m[column * 4 + k];
            return result;
        }
        // Создаёт матрицу переноса объекта на заданное смещение по X, Y и Z.
        Mat4 translate(float x, float y, float z) {
            Mat4 result = identity();
            result.m[12] = x;
            result.m[13] = y;
            result.m[14] = z;
            return result;
        }
        // Создаёт матрицу масштабирования по трём осям.
        Mat4 scale(float x, float y, float z) {
            Mat4 result = identity();
            result.m[0] = x;
            result.m[5] = y;
            result.m[10] = z;
            return result;
        }
        // Создаёт матрицу поворота вокруг оси X.
        Mat4 rotateX(float angle) {
            Mat4 result = identity();
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            result.m[5] = c;
            result.m[6] = s;
            result.m[9] = -s;
            result.m[10] = c;
            return result;
        }
        // Создаёт матрицу поворота вокруг оси Y.
        Mat4 rotateY(float angle) {
            Mat4 result = identity();
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            result.m[0] = c;
            result.m[2] = -s;
            result.m[8] = s;
            result.m[10] = c;
            return result;
        }
        // Создаёт матрицу поворота вокруг оси Z.
        Mat4 rotateZ(float angle) {
            Mat4 result = identity();
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            result.m[0] = c;
            result.m[1] = s;
            result.m[4] = -s;
            result.m[5] = c;
            return result;
        }
        constexpr float pi = 3.14159265358979323846f;
        // Переводит угол из градусов в радианы, так как sin и cos работают с радианами.
        float radians(float degrees) {
            return degrees * pi / 180.0f;
        }
        // Создаёт матрицу перспективной проекции: дальние части объекта выглядят меньше.
        Mat4 perspective(float aspect, float fov) {
            constexpr float nearPlane = 0.1f;
            constexpr float farPlane = 100.0f;
            const float f = 1.0f / std::tan(radians(fov) / 2.0f);
            Mat4 result{};
            result.m[0] = f / aspect;
            result.m[5] = f;
            result.m[10] = farPlane / (nearPlane - farPlane);
            result.m[11] = -1.0f;
            result.m[14] = (farPlane * nearPlane) / (nearPlane - farPlane);
            return result;
        }
        // Создаёт ортографическую проекцию: размер объекта не зависит от расстояния до камеры.
        Mat4 orthographic(float width, float height, float nearPlane, float farPlane) {
            Mat4 result = identity();
            // Ширина и высота задают, какой участок сцены поместится в кадр со стороны света.
            // Глубина между nearPlane и farPlane переводится в диапазон Vulkan от 0 до 1.
            result.m[0] = 2.0f / width;
            result.m[5] = 2.0f / height;
            result.m[10] = 1.0f / (nearPlane - farPlane);
            result.m[14] = nearPlane / (nearPlane - farPlane);
            return result;
        }

        using Vec3 = std::array<float, 3>;

        float dot(const Vec3& a, const Vec3& b) {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        Vec3 cross(const Vec3& a, const Vec3& b) {
            return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
                a[0] * b[1] - a[1] * b[0]};
        }

        Vec3 normalize(const Vec3& v) {
            const float length = std::sqrt(dot(v, v));
            return {v[0] / length, v[1] / length, v[2] / length};
        }

        // Строим систему координат света. Её начало находится в eye, а взгляд направлен к target.
        Mat4 lookAt(const Vec3& eye, const Vec3& target) {
            const Vec3 forward = normalize({target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]});
            // При почти вертикальном солнце используем другую опорную ось.
            const Vec3 up = std::abs(forward[1]) > 0.99f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
            // Векторные произведения дают оси вправо и вверх, перпендикулярные направлению взгляда.
            const Vec3 right = normalize(cross(forward, up));
            const Vec3 correctedUp = cross(right, forward);
            // Первые три столбца переводят в оси света. Последний учитывает перенос начала координат.
            return {{
                right[0], correctedUp[0], -forward[0], 0,
                right[1], correctedUp[1], -forward[1], 0,
                right[2], correctedUp[2], -forward[2], 0,
                -dot(right, eye), -dot(correctedUp, eye), dot(forward, eye), 1
            }};
        }

        // 2. Икосаэдр: нормали граней генерируются из векторного произведения.
        struct Vertex { float position[3]; float uv[2]; float normal[3]; };
        // UV задают три точки на картинке, которые соответствуют трём углам каждой грани.
        constexpr float faceUV[3][2] = {{0.58f, 0.01f}, {0.0f, 0.76f}, {1.0f, 0.76f}};
        constexpr float phi = 1.61803398875f;
        constexpr float positions[12][3] = {
            { 0,1,phi },{ 0,-1,phi },{ 0,1,-phi },{ 0,-1,-phi },
            { 1,phi,0 },{ -1,phi,0 },{ 1,-phi,0 },{ -1,-phi,0 },
            { phi,0,1 },{ phi,0,-1 },{ -phi,0,1 },{ -phi,0,-1 }
        };
        constexpr uint16_t faces[60] = {
            0,1,8, 0,10,1, 0,4,5, 0,8,4, 0,5,10,
            1,10,7, 1,7,6, 1,6,8,
            2,3,11, 2,9,3, 2,5,4, 2,11,5, 2,4,9,
            3,6,7, 3,9,6, 3,7,11,
            4,8,9, 5,11,10, 6,9,8, 7,10,11
        };
        // Дублируем вершины по граням, чтобы у каждой плоской грани была своя нормаль.
        const std::array<Vertex, 60> vertices = [] {
            std::array<Vertex, 60> result{};
            for (int f = 0; f < 20; ++f) {
                const auto& a = positions[faces[3 * f]];
                const auto& b = positions[faces[3 * f + 1]];
                const auto& c = positions[faces[3 * f + 2]];
                const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
                const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
                float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
                // Всегда направляем нормаль наружу икосаэдра.
                const bool inward = nx * (a[0] + b[0] + c[0]) + ny * (a[1] + b[1] + c[1]) +
                    nz * (a[2] + b[2] + c[2]) < 0;
                if (inward) {
                    nx = -nx; ny = -ny; nz = -nz;
                }
                const float inv = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                for (int j = 0;j < 3;++j) {
                    const auto& pos = positions[faces[3 * f + j]];
                    auto& v = result[3 * f + j];
                    std::copy_n(pos, 3, v.position);
                    // У каждой грани свой UV-треугольник. Учитываем порядок обхода вершин.
                    const int uvIndex = inward && j != 0 ? 3 - j : j;
                    std::copy_n(faceUV[uvIndex], 2, v.uv);
                    v.normal[0] = nx * inv; v.normal[1] = ny * inv; v.normal[2] = nz * inv;
                }
            }
            return result;
            }();
        const std::array<uint16_t, 60> indices = [] {
            std::array<uint16_t, 60> result{};
            for (uint16_t i = 0;i < 60;++i) result[i] = i;
            return result;
            }();

        // Пол лежит в плоскости XZ и состоит из двух треугольников. Нормаль смотрит вверх (+Y).
        // Большая плоскость закрывает передний план. Дальняя часть постепенно сливается с фоном в шейдере.
        constexpr Vertex floorVertices[] = {
            {{-60.0f, 0, -60.0f}, {0, 0}, {0, 1, 0}},
            {{ 60.0f, 0, -60.0f}, {1, 0}, {0, 1, 0}},
            {{ 60.0f, 0,  60.0f}, {1, 1}, {0, 1, 0}},
            {{-60.0f, 0,  60.0f}, {0, 1}, {0, 1, 0}}
        };
        constexpr uint16_t floorIndices[] = {0, 2, 1, 0, 3, 2};

        // 3. Vulkan-данные
        // std140/std430: vec4 обеспечивает одинаковое выравнивание в C++ и GLSL.
        struct alignas(16) SceneUniform {
            Mat4 viewProjection;
            // Матрица P_light * V_light переводит мировую точку в координаты проекции солнца.
            Mat4 lightViewProjection;
            float cameraPosition[4];
            float directionalDirection[4];
            float directionalColorIntensity[4];
            float ambientColorIntensity[4];
            int lightCounts[4];
        };
        struct alignas(16) ModelUniform {
            Mat4 model;
            float specular[4]; // xyz - цвет блика, w - степень блеска
            float normalMatrix[16]; // inverse(transpose(model)): масштаб корректно учитывается
        };
        struct alignas(16) PointLight {
            float position[4];
            float colorIntensity[4];
        };
        struct alignas(16) SpotLight {
            float position[4];
            float colorIntensity[4];
            float directionInnerCos[4];
            float outerCosPadding[4];
        };
        static_assert(sizeof(SceneUniform) == 208);
        static_assert(sizeof(ModelUniform) == 144);
        // Передаём флаг эффекта и время отдельно от свойств модели в UBO.
        // В студийной сцене режим Floor подсказывает шейдеру, что сейчас рисуется матовый пол.
        enum class SamplingMode : uint32_t { Regular, Animated, Floor };
        struct SamplingPush {
            float time;
            SamplingMode mode;
            // Нужна для пола. Переводит номер строки экрана в долю высоты окна от 0 до 1.
            float inverseViewportHeight;
        };
        static_assert(sizeof(SamplingPush) == 12 && offsetof(SamplingPush, mode) == 4 &&
            offsetof(SamplingPush, inverseViewportHeight) == 8);
        // Обе фигуры используют одну геометрию. Меняются положение и выбранная текстура.
        constexpr float modelPositions[] = {-1.4f, 1.4f};
        constexpr uint32_t modelCount = std::size(modelPositions);
        constexpr uint32_t animatedModel = 1;
        // Запись пола идёт после двух записей икосаэдров в том же динамическом UBO.
        constexpr uint32_t floorModel = modelCount;

        constexpr const char* textureNames[] = {"Cat with a heart", "Action cat", "Jungkook"};
        // Старый комментарий к сцене ЛР3.
        // Последний JPEG рисуется как фон и не появляется в списках текстур фигур.
        // В студийной сцене фон вычисляется шейдером, поэтому здесь остались текстуры икосаэдров.
        constexpr const char* textureFiles[] = {
            "cat-heart.jpg", "cat-action.jpg", "jungkook.jpg"
        };
        constexpr int modelTextureCount = static_cast<int>(std::size(textureNames));
        static_assert(std::size(textureNames) == std::size(textureFiles));
        std::array<Texture, std::size(textureFiles)> textures{};
        std::array<VkDescriptorSet, textures.size()> materialSets{};
        std::array<int, modelCount> selectedTextures{0, 1};
        VkSampler textureSampler = VK_NULL_HANDLE;
        uint32_t modelStride = 0;
        bool animateSampling = true;
        float samplingTime = 0.0f;
        constexpr size_t maxLights = 64; // вместимость CPU/GPU буфера, НЕ размер массива в GLSL
        Buffer vertexBuffer, indexBuffer, sceneUniformBuffer, modelUniformBuffer;
        Buffer floorVertexBuffer, floorIndexBuffer, pointBuffer, spotBuffer;
        VkDescriptorSetLayout sceneLayout = VK_NULL_HANDLE, modelLayout = VK_NULL_HANDLE;
        VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
        VkDescriptorSet sceneSet = VK_NULL_HANDLE;
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkPipeline backgroundPipeline = VK_NULL_HANDLE;
        enum class PipelineKind { Scene, Background, Shadow };
        // Разрешение карты теней задано в текселях и не зависит от размера окна или Ortho width.
        constexpr VkExtent2D shadowExtent{2048, 2048};
        constexpr VkImageSubresourceRange shadowRange{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        VkFormat shadowFormat = VK_FORMAT_UNDEFINED;
        Texture shadowMap;
        VkSampler shadowSampler = VK_NULL_HANDLE;
        VkPipeline shadowPipeline = VK_NULL_HANDLE;
        bool shadowMapInitialized = false;
        // Начальный размер области карты в единицах сцены. Ползунок меняет размер этой области.
        float shadowCoverage = 13.0f;
        float depthBiasConstant = 2.0f;
        float depthBiasSlope = 1.5f;

        std::vector<PointLight> pointLights = {
            { { 2.3f,1.5f,2.0f,0.0f },{ 1.0f,0.35f,0.25f,12.0f } }
        };
        std::vector<SpotLight> spotLights = {
            { { -2.5f,2.5f,2.0f,0.0f },{ 0.30f,0.55f,1.0f,22.0f },
             { 0.5f,-0.7f,-0.5f,16.0f },{ 32.0f,0,0,0 } }
        };
        float cameraPosition[3] = { 0.0f,2.5f,8.0f };
        float cameraRotation[3] = { -19.0f,0.0f,0.0f };
        float cameraFov = 55.0f;
        float directionalDirection[3] = { -0.6f,-1.0f,-0.5f };
        float directionalColor[3] = { 1.0f,1.0f,0.95f };
        float directionalIntensity = 1.35f;
        float ambientColor[3] = { 1.0f,1.0f,1.0f };
        float ambientIntensity = 0.28f;
        float specularColor[3] = { 0.24f,0.24f,0.24f };
        float shininess = 48.0f;

        // 4. Параметры фигуры и анимации
        float position[3] = { 0.0f, 0.0f, 0.0f };
        float rotation[3] = { 18.0f, 25.0f, 0.0f };
        float objectScale[3] = { 1.0f, 1.0f, 1.0f };
        float orbitRadius = 0.42f;
        float animationSpeed = 1.0f;
        float animationPhase = 0.0f;
        bool animationPaused = false;
        bool usePerspective = true;
        double previousTime = -1.0;

        // Создаём изображение глубины, его представление и сэмплер сравнения один раз при запуске.
        // В каждом кадре меняется содержимое изображения, а VkImage остаётся тем же.
        bool createShadowMap() {
            const auto& c = graphics::internal::context;
            // Выбранный формат должен поддерживать запись глубины и чтение с аппаратным сравнением.
            constexpr VkFormat candidates[] = {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT};
            constexpr auto requiredFeatures = VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT |
                VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
            for (const auto format : candidates) {
                VkFormatProperties3 features{.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3};
                VkFormatProperties2 properties{
                    .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &features
                };
                vkGetPhysicalDeviceFormatProperties2(c.physical_device, format, &properties);
                if ((features.optimalTilingFeatures & requiredFeatures) == requiredFeatures) {
                    shadowFormat = format;
                    break;
                }
            }
            if (shadowFormat == VK_FORMAT_UNDEFINED) {
                std::cerr << "No depth format supports shadow comparison sampling\n";
                return false;
            }

            const VkImageCreateInfo image{
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = shadowFormat,
                .extent = {shadowExtent.width, shadowExtent.height, 1},
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
            };
            const VmaAllocationCreateInfo allocation{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
            if (vmaCreateImage(c.allocator, &image, &allocation, &shadowMap.image,
                &shadowMap.allocation, nullptr) != VK_SUCCESS)
                return false;

            // Через image view один и тот же слой глубины подключается в обоих проходах.
            const VkImageViewCreateInfo view{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = shadowMap.image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = shadowFormat,
                .subresourceRange = shadowRange
            };
            if (vkCreateImageView(c.device, &view, nullptr, &shadowMap.view) != VK_SUCCESS)
                return false;

            // Сэмплер сравнит глубину точки с ближайшей глубиной в карте.
            // Оператор LESS даёт 1, когда точка ближе к солнцу, чем глубина, записанная с bias.
            const VkSamplerCreateInfo sampler{
                .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .magFilter = VK_FILTER_NEAREST,
                .minFilter = VK_FILTER_NEAREST,
                .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
                .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
                .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                .compareEnable = VK_TRUE,
                .compareOp = VK_COMPARE_OP_LESS,
                .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE
            };
            return vkCreateSampler(c.device, &sampler, nullptr, &shadowSampler) == VK_SUCCESS;
        }

        // 6. Загрузка шейдеров
        // Загружает с диска уже скомпилированный SPIR-V shader-файл.
        std::vector<uint32_t> loadShaderFile(const std::filesystem::path& path) {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file)
                throw std::runtime_error(std::string("Cannot open shader: ") + path.filename().string());
            const auto fileSize = file.tellg();
            if (fileSize <= 0 || fileSize % 4 != 0)
                throw std::runtime_error("Invalid SPIR-V file");
            std::vector<uint32_t> bytes(static_cast<size_t>(fileSize) / sizeof(uint32_t));
            file.seekg(0);
            file.read(reinterpret_cast<char*>(bytes.data()), fileSize);
            if (!file)
                throw std::runtime_error("Cannot read SPIR-V file");
            return bytes;
        }
        // Создаёт Vulkan shader module из загруженного SPIR-V-кода.
        VkShaderModule createShader(const std::filesystem::path& path) {
            auto& context = graphics::internal::context;
            const auto code = loadShaderFile(path);
            const VkShaderModuleCreateInfo shaderInfo{
                .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = code.size() * sizeof(uint32_t),
                .pCode = code.data()
            };
            VkShaderModule shaderModule = VK_NULL_HANDLE;
            if (vkCreateShaderModule(context.device, &shaderInfo, nullptr, &shaderModule) != VK_SUCCESS)
                throw std::runtime_error(std::string("Cannot create shader: ") + path.filename().string());
            return shaderModule;
        }

        // 7. Graphics pipeline
        // Настраивает graphics pipeline: шейдеры, вершины, треугольники, depth test и другие этапы отрисовки.
        bool createPipeline(const std::filesystem::path& shaderDirectory, PipelineKind kind, VkPipeline& target) {
            const bool background = kind == PipelineKind::Background;
            const bool shadow = kind == PipelineKind::Shadow;
            auto& context = graphics::internal::context;
            VkShaderModule vertexShader = VK_NULL_HANDLE;
            VkShaderModule fragmentShader = VK_NULL_HANDLE;
            try {
                vertexShader = createShader(shaderDirectory /
                    (shadow ? "shadow.vert.spv" : background ? "background.vert.spv" : "icosahedron.vert.spv"));
                // Теневому проходу достаточно позиций вершин. Глубину запишет конвейер при растеризации.
                if (!shadow)
                    fragmentShader = createShader(shaderDirectory /
                        (background ? "background.frag.spv" : "icosahedron.frag.spv"));
            }
            catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
                if (vertexShader)
                    vkDestroyShaderModule(context.device, vertexShader, nullptr);
                return false;
            }
            const VkPipelineShaderStageCreateInfo shaderStages[] = {
                {
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_VERTEX_BIT,
                    .module = vertexShader,
                    .pName = "main"
                },
                {
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                    .module = fragmentShader,
                    .pName = "main"
                }
            };
            // Описываем, как GPU должен читать одну структуру Vertex из vertex buffer.
            const VkVertexInputBindingDescription vertexBinding{
                .binding = 0,
                .stride = sizeof(Vertex),
                .inputRate = VK_VERTEX_INPUT_RATE_VERTEX
            };
            // Связываем позицию, UV и нормаль с входами вершинного шейдера.
            const VkVertexInputAttributeDescription vertexAttributes[] = {
                { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, position)) },
                { 1, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, uv)) },
                { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, normal)) }
            };
            const VkPipelineVertexInputStateCreateInfo vertexInput{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .vertexBindingDescriptionCount = background ? 0u : 1u,
                .pVertexBindingDescriptions = background ? nullptr : &vertexBinding,
                .vertexAttributeDescriptionCount = background ? 0u : shadow ? 1u : 3u,
                .pVertexAttributeDescriptions = background ? nullptr : vertexAttributes
            };
            // Каждые три индекса образуют отдельный треугольник.
            const VkPipelineInputAssemblyStateCreateInfo inputAssembly{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
            };
            const VkPipelineViewportStateCreateInfo viewportState{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                .viewportCount = 1,
                .scissorCount = 1
            };
            // Растеризатор превращает треугольники в набор фрагментов для последующей закраски.
            const VkPipelineRasterizationStateCreateInfo rasterizer{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                .polygonMode = VK_POLYGON_MODE_FILL,
                .cullMode = VK_CULL_MODE_NONE,
                .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                .depthBiasEnable = shadow ? VK_TRUE : VK_FALSE,
                .lineWidth = 1.0f
            };
            const VkPipelineMultisampleStateCreateInfo multisampling{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT
            };
            // Depth test оставляет видимыми ближайшие к камере поверхности.
            const VkPipelineDepthStencilStateCreateInfo depthStencil{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                .depthTestEnable = background ? VK_FALSE : VK_TRUE,
                .depthWriteEnable = background ? VK_FALSE : VK_TRUE,
                .depthCompareOp = VK_COMPARE_OP_LESS
            };
            const VkPipelineColorBlendAttachmentState blendAttachment{
                .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT
            };
            const VkPipelineColorBlendStateCreateInfo colorBlending{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = shadow ? 0u : 1u,
                .pAttachments = shadow ? nullptr : &blendAttachment
            };
            const VkDynamicState dynamicStates[] = {
                VK_DYNAMIC_STATE_VIEWPORT,
                VK_DYNAMIC_STATE_SCISSOR,
                VK_DYNAMIC_STATE_DEPTH_BIAS
            };
            const VkPipelineDynamicStateCreateInfo dynamicState{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .dynamicStateCount = shadow ? 3u : 2u,
                .pDynamicStates = dynamicStates
            };
            // Для Dynamic Rendering формат карты задаётся здесь, а её image view передаётся в кадре.
            const VkPipelineRenderingCreateInfo renderingFormats{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                .depthAttachmentFormat = shadowFormat
            };
            const VkGraphicsPipelineCreateInfo pipelineInfo{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = shadow ? &renderingFormats : nullptr,
                .stageCount = shadow ? 1u : 2u,
                .pStages = shaderStages,
                .pVertexInputState = &vertexInput,
                .pInputAssemblyState = &inputAssembly,
                .pViewportState = &viewportState,
                .pRasterizationState = &rasterizer,
                .pMultisampleState = &multisampling,
                .pDepthStencilState = &depthStencil,
                .pColorBlendState = &colorBlending,
                .pDynamicState = &dynamicState,
                .layout = pipelineLayout,
                .renderPass = shadow ? VK_NULL_HANDLE : context.render_pass,
                .subpass = 0
            };
            const VkResult result = vkCreateGraphicsPipelines(
                context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &target
            );
            vkDestroyShaderModule(context.device, fragmentShader, nullptr);
            vkDestroyShaderModule(context.device, vertexShader, nullptr);
            return result == VK_SUCCESS;
        }

        // Sun direction задаёт, куда летят параллельные лучи.
        // Из этого направления каждый кадр строится вид со стороны солнца.
        Mat4 makeLightViewProjection() {
            const Vec3 sunDirection{directionalDirection[0], directionalDirection[1], directionalDirection[2]};
            const Vec3 forward = dot(sunDirection, sunDirection) > 0.00001f
                ? normalize(sunDirection) : Vec3{0, -1, 0};
            // Центр карты привязан к сцене. Солнце смотрит на него вдоль своих лучей.
            constexpr Vec3 target{0, -0.5f, 0};
            constexpr float lightDistance = 16.0f;
            // Виртуальный глаз отодвигается от центра сцены против направления лучей.
            const Vec3 eye{target[0] - lightDistance * forward[0],
                target[1] - lightDistance * forward[1], target[2] - lightDistance * forward[2]};
            // Сначала переводим точку в координаты света с lookAt, затем применяем ортографию.
            // Ortho width задаёт ширину и высоту квадратной области, из которой строится карта.
            return multiply(orthographic(shadowCoverage, shadowCoverage, 0.1f, 36.0f), lookAt(eye, target));
        }

        // Оба прохода обходят одни и те же модели и используют те же смещения в UBO.
        void drawGeometry(VkCommandBuffer cmd, bool colorPass) {
            // Подключаем descriptor set, через который shader получает MVP-матрицу и цвет.
            // В ЛР4 этот же набор также содержит матрицу света и доступ к карте глубины.
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipelineLayout, 0, 1, &sceneSet, 0, nullptr);
            constexpr VkDeviceSize vertexOffset = 0;
            // Подключаем буферы геометрии: позиции, UV, нормали и индексы треугольников.
            vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer.handle, &vertexOffset);
            vkCmdBindIndexBuffer(cmd, indexBuffer.handle, 0, VK_INDEX_TYPE_UINT16);
            for (uint32_t i = 0; i < modelCount; ++i) {
                // Набор дескрипторов выбирает картинку, смещение в байтах выбирает запись модели.
                const uint32_t modelOffset = i * modelStride;
                const auto& materialSet = materialSets[selectedTextures[i]];
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    pipelineLayout, 1, 1, &materialSet, 1, &modelOffset);
                if (colorPass) {
                    // Галочка влияет только на правый икосаэдр. Слева всегда обычное сэмплирование.
                    const auto mode = i == animatedModel && animateSampling
                        ? SamplingMode::Animated : SamplingMode::Regular;
                    const SamplingPush sampling{samplingTime, mode, 0.0f};
                    vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(sampling), &sampling);
                }
                vkCmdDrawIndexed(cmd, static_cast<uint32_t>(indices.size()), 1, 0, 0, 0);
            }

            const uint32_t floorOffset = floorModel * modelStride;
            // Общий layout требует корректный набор. Матовый пол использует цвет из шейдера.
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipelineLayout, 1, 1, &materialSets.front(), 1, &floorOffset);
            if (colorPass) {
                const float height = static_cast<float>(graphics::internal::context.swapchain_extent.height);
                const SamplingPush sampling{0.0f, SamplingMode::Floor, 1.0f / height};
                vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(sampling), &sampling);
            }
            vkCmdBindVertexBuffers(cmd, 0, 1, &floorVertexBuffer.handle, &vertexOffset);
            vkCmdBindIndexBuffer(cmd, floorIndexBuffer.handle, 0, VK_INDEX_TYPE_UINT16);
            vkCmdDrawIndexed(cmd, static_cast<uint32_t>(std::size(floorIndices)), 1, 0, 0, 0);
        }

        // Первый проход кадра. Отрисовываем сцену со стороны солнца во внеэкранное изображение глубины.
        void renderShadowMap(VkCommandBuffer cmd) {
            constexpr auto depthStages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            // Первый кадр начинает с UNDEFINED, последующие — после чтения карты шейдером.
            VkImageMemoryBarrier barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .srcAccessMask = shadowMapInitialized ? VkAccessFlags{VK_ACCESS_SHADER_READ_BIT} : 0u,
                .dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .oldLayout = shadowMapInitialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = shadowMap.image,
                .subresourceRange = shadowRange
            };
            const auto previousStage = shadowMapInitialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            vkCmdPipelineBarrier(cmd, previousStage, depthStages, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            // Очищаем карту значением 1.0, то есть максимальной глубиной.
            // Сохраняем результат после прохода, чтобы основной шейдер смог его прочитать.
            const VkRenderingAttachmentInfo depthAttachment{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = shadowMap.view,
                .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                .clearValue = {.depthStencil = {1.0f, 0}}
            };
            const VkRenderingInfo rendering{
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = {{0, 0}, shadowExtent},
                .layerCount = 1,
                .pDepthAttachment = &depthAttachment
            };
            const VkViewport viewport{0.0f, 0.0f, static_cast<float>(shadowExtent.width),
                static_cast<float>(shadowExtent.height), 0.0f, 1.0f};
            vkCmdBeginRendering(cmd, &rendering);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline);
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &rendering.renderArea);
            // Bias слегка отодвигает записанную глубину и уменьшает артефакты самозатенения.
            // Первый коэффициент действует на каждую грань, второй учитывает наклон грани.
            vkCmdSetDepthBias(cmd, depthBiasConstant, 0.0f, depthBiasSlope);
            // Используем те же положения фигур и пола, что и в цветном проходе.
            drawGeometry(cmd, false);
            vkCmdEndRendering(cmd);

            // После записи глубина доступна для sampler2DShadow в основном проходе.
            barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(cmd, depthStages, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            shadowMapInitialized = true;
        }
    } // namespace

    bool initialize(const std::filesystem::path& assetDirectory) {
        auto& c = graphics::internal::context;
        // GPU требует, чтобы начало каждой записи в динамическом UBO было выровнено.
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(c.physical_device, &properties);
        const VkDeviceSize alignment = properties.limits.minUniformBufferOffsetAlignment;
        modelStride = static_cast<uint32_t>((sizeof(ModelUniform) + alignment - 1) / alignment * alignment);

        if (!uploadMesh(vertices.data(), sizeof(vertices), vertexBuffer, indices.data(), sizeof(indices), indexBuffer) ||
            !uploadMesh(floorVertices, sizeof(floorVertices), floorVertexBuffer,
                floorIndices, sizeof(floorIndices), floorIndexBuffer) ||
            !createShadowMap() ||
            !createBuffer(sizeof(SceneUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sceneUniformBuffer) ||
            !createBuffer((modelCount + 1) * modelStride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, modelUniformBuffer) ||
            !createBuffer(maxLights * sizeof(PointLight), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, pointBuffer) ||
            !createBuffer(maxLights * sizeof(SpotLight), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, spotBuffer))
            return (shutdown(), false);

        const auto textureDirectory = assetDirectory / "textures";
        for (size_t i = 0; i < textures.size(); ++i) {
            if (!loadTexture(textureDirectory / textureFiles[i], textures[i]))
                return (shutdown(), false);
        }
        // Линейная фильтрация смешивает соседние тексели. Координаты за краем дают цвет края.
        const VkSamplerCreateInfo samplerInfo{
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR,
            .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .maxAnisotropy = 1.0f
        };
        if (vkCreateSampler(c.device, &samplerInfo, nullptr, &textureSampler) != VK_SUCCESS)
            return (shutdown(), false);

        constexpr auto modelStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        const VkDescriptorSetLayoutBinding sceneBindings[] = {
            {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, modelStages, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
        };
        const VkDescriptorSetLayoutBinding modelBindings[] = {
            {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, modelStages, nullptr},
            {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
        };
        VkDescriptorSetLayoutCreateInfo desc{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(std::size(sceneBindings)),
            .pBindings = sceneBindings
        };
        if (vkCreateDescriptorSetLayout(c.device, &desc, nullptr, &sceneLayout) != VK_SUCCESS)
            return (shutdown(), false);
        desc.bindingCount = static_cast<uint32_t>(std::size(modelBindings));
        desc.pBindings = modelBindings;
        if (vkCreateDescriptorSetLayout(c.device, &desc, nullptr, &modelLayout) != VK_SUCCESS)
            return (shutdown(), false);

        const VkDescriptorSetLayout layouts[] = {sceneLayout, modelLayout};
        const VkPushConstantRange samplingRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SamplingPush)};
        const VkPipelineLayoutCreateInfo pipelineLayoutInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = static_cast<uint32_t>(std::size(layouts)),
            .pSetLayouts = layouts,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &samplingRange
        };
        if (vkCreatePipelineLayout(c.device, &pipelineLayoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS)
            return (shutdown(), false);

        const auto materialCount = static_cast<uint32_t>(materialSets.size());
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, materialCount},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, materialCount + 1}
        };
        const VkDescriptorPoolCreateInfo pool{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1 + materialCount,
            .poolSizeCount = static_cast<uint32_t>(std::size(sizes)),
            .pPoolSizes = sizes
        };
        if (vkCreateDescriptorPool(c.device, &pool, nullptr, &descriptorPool) != VK_SUCCESS)
            return (shutdown(), false);

        VkDescriptorSetAllocateInfo allocate{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool,
            .descriptorSetCount = 1,
            .pSetLayouts = &sceneLayout
        };
        if (vkAllocateDescriptorSets(c.device, &allocate, &sceneSet) != VK_SUCCESS)
            return (shutdown(), false);

        const VkDescriptorBufferInfo sceneBuffers[] = {
            {sceneUniformBuffer.handle, 0, sizeof(SceneUniform)},
            {pointBuffer.handle, 0, maxLights * sizeof(PointLight)},
            {spotBuffer.handle, 0, maxLights * sizeof(SpotLight)}
        };
        VkWriteDescriptorSet sceneWrites[std::size(sceneBindings)]{};
        for (uint32_t i = 0; i < std::size(sceneBuffers); ++i) {
            sceneWrites[i] = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = sceneSet,
                .dstBinding = i,
                .descriptorCount = 1,
                .descriptorType = sceneBindings[i].descriptorType,
                .pBufferInfo = &sceneBuffers[i]
            };
        }
        // Привязываем пару image view + сэмплер к set 0, binding 3 для sampler2DShadow.
        const VkDescriptorImageInfo shadowInfo{
            shadowSampler, shadowMap.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        };
        sceneWrites[3] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = sceneSet,
            .dstBinding = 3,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &shadowInfo
        };
        vkUpdateDescriptorSets(c.device, static_cast<uint32_t>(std::size(sceneWrites)), sceneWrites, 0, nullptr);

        // Один набор на текстуру. Все наборы используют один и тот же dynamic UBO.
        allocate.pSetLayouts = &modelLayout;
        // Дескриптор описывает размер одной записи. Её начало выбирается при рисовании.
        const VkDescriptorBufferInfo modelInfo{modelUniformBuffer.handle, 0, sizeof(ModelUniform)};
        for (size_t i = 0; i < textures.size(); ++i) {
            if (vkAllocateDescriptorSets(c.device, &allocate, &materialSets[i]) != VK_SUCCESS)
                return (shutdown(), false);
            const VkDescriptorImageInfo imageInfo{
                textureSampler, textures[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
            };
            const VkWriteDescriptorSet writes[] = {
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = materialSets[i],
                    .dstBinding = 0,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                    .pBufferInfo = &modelInfo
                },
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = materialSets[i],
                    .dstBinding = 1,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    .pImageInfo = &imageInfo
                }
            };
            vkUpdateDescriptorSets(c.device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
        }
        const auto shaderDirectory = assetDirectory / "shaders";
        if (!createPipeline(shaderDirectory, PipelineKind::Scene, pipeline) ||
            !createPipeline(shaderDirectory, PipelineKind::Background, backgroundPipeline) ||
            !createPipeline(shaderDirectory, PipelineKind::Shadow, shadowPipeline))
            return (shutdown(), false);
        return true;
    }

    // 9. Освобождение ресурсов.
    void shutdown() {
        auto& c = graphics::internal::context;
        if (c.graphics_queue)vkQueueWaitIdle(c.graphics_queue);
        if (pipeline)vkDestroyPipeline(c.device, pipeline, nullptr);
        if (backgroundPipeline)vkDestroyPipeline(c.device, backgroundPipeline, nullptr);
        if (shadowPipeline) vkDestroyPipeline(c.device, shadowPipeline, nullptr);
        shadowPipeline = VK_NULL_HANDLE;
        backgroundPipeline = VK_NULL_HANDLE;
        if (pipelineLayout)vkDestroyPipelineLayout(c.device, pipelineLayout, nullptr);
        if (descriptorPool)vkDestroyDescriptorPool(c.device, descriptorPool, nullptr);
        if (sceneLayout)vkDestroyDescriptorSetLayout(c.device, sceneLayout, nullptr);
        if (modelLayout)vkDestroyDescriptorSetLayout(c.device, modelLayout, nullptr);
        pipeline = VK_NULL_HANDLE;pipelineLayout = VK_NULL_HANDLE;
        descriptorPool = VK_NULL_HANDLE;sceneLayout = VK_NULL_HANDLE;modelLayout = VK_NULL_HANDLE;
        if (textureSampler) vkDestroySampler(c.device, textureSampler, nullptr);
        textureSampler = VK_NULL_HANDLE;
        if (shadowSampler) vkDestroySampler(c.device, shadowSampler, nullptr);
        shadowSampler = VK_NULL_HANDLE;
        destroyTexture(shadowMap);
        shadowFormat = VK_FORMAT_UNDEFINED;
        shadowMapInitialized = false;
        for (auto& texture : textures)
            destroyTexture(texture);
        destroyBuffer(spotBuffer);destroyBuffer(pointBuffer);
        destroyBuffer(modelUniformBuffer);destroyBuffer(sceneUniformBuffer);
        destroyBuffer(floorIndexBuffer);destroyBuffer(floorVertexBuffer);
        destroyBuffer(indexBuffer);destroyBuffer(vertexBuffer);
    }

    // 10. Управление сценой через ImGui в реальном времени.
    void update(double time) {
        if (previousTime < 0.0)previousTime = time;
        const double delta = std::clamp(time - previousTime, 0.0, 0.1);previousTime = time;
        if (!animationPaused)animationPhase += animationSpeed * static_cast<float>(delta);
        // Пауза вращения не останавливает время текстуры: эффект виден даже на неподвижной грани.
        samplingTime = static_cast<float>(std::fmod(time, 60.0 * pi));
        ImGui::SetNextWindowPos(ImVec2(12.0f, 12.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(350.0f, 365.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(ImVec2(330.0f, 260.0f), ImVec2(FLT_MAX, FLT_MAX));
        ImGui::Begin("Lab 4: shadow mapping (variant 11)");
        ImGui::PushItemWidth(-148.0f);
        if (ImGui::CollapsingHeader("Textures", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Combo("Left texture", &selectedTextures[0], textureNames, modelTextureCount);
            ImGui::Combo("Right texture", &selectedTextures[1], textureNames, modelTextureCount);
            ImGui::Checkbox("Animated sampling (right)", &animateSampling);
        }
        if (ImGui::CollapsingHeader("Camera")) {
            ImGui::DragFloat3("Camera position", cameraPosition, 0.05f);
            ImGui::SliderFloat3("Camera rotation XYZ", cameraRotation, -180.0f, 180.0f);
            ImGui::SliderFloat("Field of view", &cameraFov, 20.0f, 110.0f);
            ImGui::Checkbox("Perspective projection", &usePerspective);
        }
        if (ImGui::CollapsingHeader("Objects and material")) {
            ImGui::DragFloat3("Object position", position, 0.02f);
            ImGui::DragFloat3("Object rotation", rotation, 0.5f);
            ImGui::DragFloat3("Object scale", objectScale, 0.01f, 0.1f, 4.0f);
            ImGui::ColorEdit3("Specular color", specularColor);
            ImGui::SliderFloat("Shininess", &shininess, 1.0f, 256.0f);
            ImGui::Checkbox("Pause animation", &animationPaused);
            ImGui::SliderFloat("Orbit speed", &animationSpeed, 0.0f, 4.0f);
            ImGui::SliderFloat("Orbit radius", &orbitRadius, 0.0f, 2.0f);
        }
        // ImGui обновляет параметры до записи команд кадра, поэтому результат видно сразу.
        if (ImGui::CollapsingHeader("Sun and shadows", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::DragFloat3("Sun direction", directionalDirection, 0.02f);
            ImGui::SliderFloat("Ortho width", &shadowCoverage, 4.0f, 30.0f, "%.1f");
            ImGui::Text("Coverage %.1f x %.1f", shadowCoverage, shadowCoverage);
            ImGui::SliderFloat("Depth bias constant", &depthBiasConstant, 0.0f, 8.0f);
            ImGui::SliderFloat("Depth bias slope", &depthBiasSlope, 0.0f, 4.0f);
        }
        if (ImGui::CollapsingHeader("Directional and ambient light")) {
            ImGui::ColorEdit3("Directional color", directionalColor);
            ImGui::SliderFloat("Directional intensity", &directionalIntensity, 0.0f, 15.0f);
            ImGui::ColorEdit3("Ambient color", ambientColor);
            ImGui::SliderFloat("Ambient intensity", &ambientIntensity, 0.0f, 1.0f);
        }
        if (ImGui::CollapsingHeader("Point lights")) {
            if (pointLights.size() < maxLights && ImGui::Button("Add point light"))
                pointLights.push_back({ { 0,2,2,0 },{ 1,0.8f,0.5f,12 } });
            for (size_t i = 0;i < pointLights.size();) {
                ImGui::PushID(static_cast<int>(i) + 1000);
                ImGui::Separator();ImGui::Text("Point %d", static_cast<int>(i) + 1);
                ImGui::DragFloat3("Position", pointLights[i].position, 0.05f);
                ImGui::ColorEdit3("Color", pointLights[i].colorIntensity);
                ImGui::SliderFloat("Intensity", &pointLights[i].colorIntensity[3], 0.0f, 100.0f);
                bool remove = ImGui::Button("Delete point light");ImGui::PopID();
                if (remove)pointLights.erase(pointLights.begin() + static_cast<std::ptrdiff_t>(i));else ++i;
            }
        }
        if (ImGui::CollapsingHeader("Spot lights")) {
            if (spotLights.size() < maxLights && ImGui::Button("Add spot light"))
                spotLights.push_back({ { 0,3,2,0 },{ 0.6f,0.7f,1,20 },{ 0,-1,-0.5f,16 },{ 28,0,0,0 } });
            for (size_t i = 0;i < spotLights.size();) {
                auto& l = spotLights[i];ImGui::PushID(static_cast<int>(i) + 2000);
                ImGui::Separator();ImGui::Text("Spot %d", static_cast<int>(i) + 1);
                ImGui::DragFloat3("Position", l.position, 0.05f);
                ImGui::DragFloat3("Direction", l.directionInnerCos, 0.02f);
                ImGui::ColorEdit3("Color", l.colorIntensity);
                ImGui::SliderFloat("Intensity", &l.colorIntensity[3], 0.0f, 100.0f);
                // Углы храним в градусах для понятного управления.
                ImGui::SliderFloat("Inner angle", &l.directionInnerCos[3], 1.0f, 85.0f);
                ImGui::SliderFloat("Outer angle", &l.outerCosPadding[0], l.directionInnerCos[3], 89.0f);
                l.outerCosPadding[0] = std::max(l.outerCosPadding[0], l.directionInnerCos[3]);
                bool remove = ImGui::Button("Delete spot light");ImGui::PopID();
                if (remove)spotLights.erase(spotLights.begin() + static_cast<std::ptrdiff_t>(i));else ++i;
            }
        }
        ImGui::PopItemWidth();
        ImGui::End();
    }

    // 11. Отрисовка

    // Формирует матрицы текущего кадра и записывает команды отрисовки икосаэдра.
    void render(const graphics::internal::FrameData& fd) {
        auto& context = graphics::internal::context;
        if (!fd.command_buffer || !fd.framebuffer)
            return;
        // Отношение ширины окна к высоте нужно для правильной формы проекции.
        const float aspect =
            static_cast<float>(context.swapchain_extent.width) /
            static_cast<float>(context.swapchain_extent.height);
        // Доп. №1: выбираем тип проекции.
        const Mat4 projection = usePerspective ? perspective(aspect, cameraFov) : orthographic(4.0f * aspect, 4.0f, 0.1f, 100.0f);
        // View = обратная матрица перемещения и поворота камеры.
        const Mat4 view = multiply(
            multiply(rotateX(radians(-cameraRotation[0])), rotateY(radians(-cameraRotation[1]))),
            multiply(rotateZ(radians(-cameraRotation[2])),
                translate(-cameraPosition[0], -cameraPosition[1], -cameraPosition[2])));
        // Доп. №3: движение по сложной траектории.
        const Mat4 orbit = translate(
            orbitRadius * std::cos(animationPhase),
            0.35f * std::sin(2.0f * animationPhase),
            orbitRadius * std::sin(animationPhase)
        );
        const Mat4 userTranslation = translate(position[0], position[1], position[2]);
        const Mat4 rotationZ = rotateZ(radians(rotation[2] + animationPhase * 30.0f));
        const Mat4 rotationY = rotateY(radians(rotation[1] + animationPhase * 50.0f));
        const Mat4 rotationX = rotateX(radians(rotation[0]));
        constexpr float baseScale = 0.65f;
        const Mat4 scaling = scale(baseScale * objectScale[0], baseScale * objectScale[1], baseScale * objectScale[2]);
        // Model-матрица объединяет масштабирование, поворот, пользовательский перенос и движение по траектории.
        const Mat4 model = multiply(
            multiply(userTranslation, orbit),
            multiply(
                multiply(rotationZ, rotationY),
                multiply(rotationX, scaling)
            )
        );
        SceneUniform scene{};
        scene.viewProjection = multiply(projection, view);
        // Одна и та же матрица нужна для записи глубины и для поиска точки в готовой карте.
        scene.lightViewProjection = makeLightViewProjection();
        for (int k = 0;k < 3;++k) {
            scene.cameraPosition[k] = cameraPosition[k];
            scene.directionalDirection[k] = directionalDirection[k];
            scene.directionalColorIntensity[k] = directionalColor[k];
            scene.ambientColorIntensity[k] = ambientColor[k];
        }
        scene.directionalColorIntensity[3] = directionalIntensity;
        scene.ambientColorIntensity[3] = ambientIntensity;
        scene.lightCounts[0] = static_cast<int>(pointLights.size());
        scene.lightCounts[1] = static_cast<int>(spotLights.size());
        ModelUniform material{};
        std::copy_n(specularColor, 3, material.specular);
        material.specular[3] = shininess;
        // Normal matrix = транспонированная обратная от матрицы модели.
        // Для T*R*S нормали преобразуются R*inverse(S); перенос на них не действует.
        const Mat4 rotationOnly = multiply(rotationZ, multiply(rotationY, rotationX));
        const Mat4 normalMatrix = multiply(rotationOnly, scale(
            1.0f / scaling.m[0], 1.0f / scaling.m[5], 1.0f / scaling.m[10]));
        std::memcpy(material.normalMatrix, normalMatrix.m, sizeof(material.normalMatrix));
        // std430 buffer: передаём только активную часть массива, длина в shader не фиксирована.
        std::vector<SpotLight> gpuSpots = spotLights;
        for (auto& l : gpuSpots) {
            l.directionInnerCos[3] = std::cos(radians(l.directionInnerCos[3]));
            l.outerCosPadding[0] = std::cos(radians(l.outerCosPadding[0]));
        }
        if (!writeBuffer(sceneUniformBuffer, &scene, sizeof(scene)) ||
            (!pointLights.empty() && !writeBuffer(pointBuffer, pointLights.data(), pointLights.size() * sizeof(PointLight))) ||
            (!gpuSpots.empty() && !writeBuffer(spotBuffer, gpuSpots.data(), gpuSpots.size() * sizeof(SpotLight))))
            std::cerr << "Vulkan buffer update failed\n";
        // Записываем свойства обеих фигур в один буфер: левая в начало, правая на один шаг дальше.
        for (uint32_t i = 0; i < modelCount; ++i) {
            material.model = multiply(translate(modelPositions[i], 0.0f, 0.0f), model);
            if (!writeBuffer(modelUniformBuffer, &material, sizeof(material), i * modelStride))
                std::cerr << "Model UBO update failed\n";
        }
        // Опускаем пол под фигуры. Нулевой цвет блика делает поверхность матовой.
        ModelUniform floorMaterial{};
        floorMaterial.model = translate(0.0f, -1.55f, 0.0f);
        floorMaterial.specular[3] = 1.0f;
        const Mat4 floorNormals = identity();
        std::memcpy(floorMaterial.normalMatrix, floorNormals.m, sizeof(floorMaterial.normalMatrix));
        if (!writeBuffer(modelUniformBuffer, &floorMaterial, sizeof(floorMaterial), floorModel * modelStride))
            std::cerr << "Floor UBO update failed\n";

        // Дальше идёт обычная запись команд Vulkan.
        // Начинаем заново записывать команды для текущего кадра.
        vkResetCommandBuffer(fd.command_buffer, 0);
        const VkCommandBufferBeginInfo commandBufferBegin{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
        };
        vkBeginCommandBuffer(fd.command_buffer, &commandBufferBegin);
        // Карта строится заново перед цветным проходом, когда позы моделей и направление уже заданы.
        renderShadowMap(fd.command_buffer);
        const VkClearValue clearValues[] = {
            { .color = { { 0.0f, 0.0f, 0.0f, 1.0f } } },
            { .depthStencil = { 1.0f, 0 } }
        };
        const VkRenderPassBeginInfo renderPassBegin{
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = context.render_pass,
            .framebuffer = fd.framebuffer,
            .renderArea = { { 0, 0 }, context.swapchain_extent },
            .clearValueCount = 2,
            .pClearValues = clearValues
        };
        // Начинаем render pass и выбираем созданный graphics pipeline.
        vkCmdBeginRenderPass(fd.command_buffer, &renderPassBegin, VK_SUBPASS_CONTENTS_INLINE);

        // Отрицательная высота переворачивает ось Y для Vulkan.
        const VkViewport viewport{
            0.0f,
            static_cast<float>(context.swapchain_extent.height),
            static_cast<float>(context.swapchain_extent.width),
            -static_cast<float>(context.swapchain_extent.height),
            0.0f,
            1.0f
        };
        const VkRect2D scissor{ { 0, 0 }, context.swapchain_extent };
        vkCmdSetViewport(fd.command_buffer, 0, 1, &viewport);
        vkCmdSetScissor(fd.command_buffer, 0, 1, &scissor);

        // Старые комментарии описывают фотофон ЛР3 и его привязку.
        // Сначала рисуем фотографию в координатах экрана, без освещения и проверки глубины.
        // Фон читает только текстуру. Смещение 0 нужно для привязки общего layout с динамическим UBO.
        // Градиент студии вычисляется из экранных координат, поэтому для него нет привязки текстуры.
        // Сначала рисуем градиент в координатах экрана, без проверки глубины.
        vkCmdBindPipeline(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, backgroundPipeline);
        vkCmdDraw(fd.command_buffer, 3, 1, 0, 0);

        vkCmdBindPipeline(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        // Во втором проходе точки видны глазами камеры. Освещение от солнца учитывает готовую карту.
        drawGeometry(fd.command_buffer, true);
        vkCmdEndRenderPass(fd.command_buffer);
        vkEndCommandBuffer(fd.command_buffer);
    }
} // namespace application
