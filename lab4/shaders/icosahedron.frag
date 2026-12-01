#version 450
layout(location=0) in vec3 worldPosition;
layout(location=1) in vec3 worldNormal;
layout(location=2) in vec2 uv;
layout(location=3) in vec4 lightPosition;
layout(location=0) out vec4 outColor;
layout(std140,set=0,binding=0) uniform Scene {
    mat4 viewProjection;
    mat4 lightViewProjection;
    vec4 cameraPosition;
    vec4 directionalDirection;
    vec4 directionalColorIntensity;
    vec4 ambientColorIntensity;
    ivec4 lightCounts;
} scene;
layout(std140,set=1,binding=0) uniform Model {
    mat4 model;
    vec4 specular;
    mat4 normalMatrix;
} material;
layout(set=1,binding=1) uniform sampler2D albedoTexture;
layout(set=0,binding=3) uniform sampler2DShadow shadowMap;
layout(push_constant) uniform Sampling {
    float time;
    uint mode;
    float inverseViewportHeight;
} sampling;

const uint FLOOR = 2u;

vec3 sampleAlbedo() {
    // Базовый серый цвет пола задан прямо в коде. Освещение и тени вычисляются ниже.
    if (sampling.mode == FLOOR)
        return vec3(0.365, 0.398, 0.435);

    // Обычное сэмплирование: берём цвет картинки по интерполированным UV.
    if (sampling.mode == 0u)
        return texture(albedoTexture, uv).rgb;

    // Две выборки из одного изображения по разным UV. Волна и сдвиг меняются со временем.
    float t = sampling.time;
    vec2 wave = 0.10 * vec2(sin(12.0 * uv.y + 2.0 * t), cos(10.0 * uv.x - 2.0 * t));
    vec2 split = vec2(0.07 + 0.04 * sin(t), 0.035 * cos(t));
    vec3 first = texture(albedoTexture, uv + wave + split).rgb;
    vec3 second = texture(albedoTexture, uv + wave - split).rgb;

    // Два цветовых множителя дают тёплую и холодную копии изображения.
    vec3 warm = first * vec3(1.30, 0.50, 0.35);
    vec3 cool = second * vec3(0.35, 0.95, 1.30);
    return mix(warm, cool, 0.50 + 0.20 * sin(t + 6.0 * uv.y));
}
struct PointLight { vec4 position; vec4 colorIntensity; };
struct SpotLight { vec4 position; vec4 colorIntensity; vec4 directionInnerCos; vec4 outerCosPadding; };
// Массивы в шейдере без фиксированного размера (storage buffers, std430).
layout(std430,set=0,binding=1) readonly buffer Points { PointLight lights[]; } points;
layout(std430,set=0,binding=2) readonly buffer Spots { SpotLight lights[]; } spots;
vec3 N,V,baseColor;
// Диффузная и зеркальная составляющие Блинна-Фонга.
vec3 blinnPhong(vec3 L,vec3 lightColor){
    float diffuse=max(dot(N,L),0.0);
    if(diffuse<=0.0)return vec3(0.0);
    vec3 H=normalize(L+V);
    float spec=pow(max(dot(N,H),0.0),material.specular.w);
    return lightColor*(baseColor*diffuse+material.specular.rgb*spec);
}

float sunVisibility() {
    vec3 projected = lightPosition.xyz / lightPosition.w;
    // Положительная высота viewport карты: NDC [-1, 1] переходит в UV [0, 1].
    vec2 shadowUV = projected.xy * 0.5 + 0.5;
    // Vulkan уже хранит Z в диапазоне [0, 1].
    if (projected.z < 0.0 || projected.z >= 1.0 ||
        any(lessThan(shadowUV, vec2(0.0))) || any(greaterThanEqual(shadowUV, vec2(1.0))))
        return 1.0;
    // Первые два числа выбирают тексел карты, третье задаёт глубину текущей точки.
    // Сэмплер возвращает 1 для света и 0 для тени от солнца.
    return texture(shadowMap, vec3(shadowUV, projected.z));
}

void main(){
    N=normalize(worldNormal);
    V=normalize(scene.cameraPosition.xyz-worldPosition);
    // Альбедо — базовый цвет поверхности, к которому дальше применяем освещение.
    baseColor=sampleAlbedo();
    vec3 result=scene.ambientColorIntensity.rgb*scene.ambientColorIntensity.a*baseColor;
    vec3 direction=-scene.directionalDirection.xyz;
    // Маска тени умножается только на вклад солнца. Рассеянный свет и лампы считаются отдельно.
    if(dot(direction,direction)>0.00001)
        result+=sunVisibility()*blinnPhong(normalize(direction),
            scene.directionalColorIntensity.rgb*scene.directionalColorIntensity.a);
    for(int i=0;i<scene.lightCounts.x;++i){
        vec3 delta=points.lights[i].position.xyz-worldPosition;
        float d2=max(dot(delta,delta),0.01);
        vec3 color=points.lights[i].colorIntensity.rgb*points.lights[i].colorIntensity.a/d2;
        result+=blinnPhong(normalize(delta),color);
    }
    for(int i=0;i<scene.lightCounts.y;++i){
        vec3 delta=spots.lights[i].position.xyz-worldPosition;
        float d2=max(dot(delta,delta),0.01);
        vec3 dir=spots.lights[i].directionInnerCos.xyz;
        if(dot(dir,dir)<0.00001)continue;
        // cos угла между осью прожектора и направлением к освещаемой точке.
        float theta=dot(normalize(-delta),normalize(dir));
        float inner=spots.lights[i].directionInnerCos.w;
        float outer=spots.lights[i].outerCosPadding.x;
        float softness=clamp((theta-outer)/max(inner-outer,0.00001),0.0,1.0);
        vec3 color=spots.lights[i].colorIntensity.rgb*spots.lights[i].colorIntensity.a*softness/d2;
        result+=blinnPhong(normalize(delta),color);
    }
    if (sampling.mode == FLOOR) {
        // Переводим координату строки из пикселей в долю высоты окна.
        float screenY = gl_FragCoord.y * sampling.inverseViewportHeight;
        // Подбираем тот же цвет фона, который рисует background.frag на этой строке.
        vec3 backdrop = mix(vec3(0.105, 0.145, 0.205), vec3(0.355, 0.400, 0.465),
            smoothstep(0.0, 0.62, screenY));
        // Дальняя часть пола растворяется в фоне. Тени рядом с фигурами видны полностью.
        float distanceFromCamera = length(scene.cameraPosition.xyz - worldPosition);
        result = mix(result, backdrop, smoothstep(15.0, 34.0, distanceFromCamera));
    }
    outColor=vec4(result,1.0);
}
