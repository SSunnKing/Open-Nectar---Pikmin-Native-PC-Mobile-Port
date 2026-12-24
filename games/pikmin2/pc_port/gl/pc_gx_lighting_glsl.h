#ifndef PC_GX_LIGHTING_GLSL_H
#define PC_GX_LIGHTING_GLSL_H

// One loop per channel, written against that channel's uniforms. GLSL copies an
// array parameter on every call, and PowerVR's compiler has crashed on them.
#ifdef PIKMIN2_GX_LIGHT_ATTN
// The GX lighting equation as the hardware evaluates it for GX_AF_SPOT: the
// angular quadratic in cos(spot axis, light->vertex) over the distance
// quadratic. Pikmin 2 builds both through GXInitLightSpot and
// GXInitLightDistAttn (title, map lights), so the polynomial-as-factor form the
// Pikmin 1 renderer used left every spot-lit surface at the ambient level.
// GXInitLightDir stores the direction pointing away from the light, so the
// cosine the hardware uses is against its negation.
#define PC_GX_LIGHT_ATTN(SET) \
    "            float cosA = max(dot(L, -normalize(uLightDir" SET "[i].xyz)), 0.0);\n" \
    "            float aat = max(uLightA" SET "[i].x + uLightA" SET "[i].y * cosA + uLightA" SET "[i].z * cosA * cosA, 0.0);\n" \
    "            float dat = uLightK" SET "[i].x + uLightK" SET "[i].y * dist + uLightK" SET "[i].z * dist * dist;\n" \
    "            diff *= (dat > 1e-5) ? aat / dat : 0.0;\n"
#else
#define PC_GX_LIGHT_ATTN(SET) \
    "            diff *= clamp(uLightK" SET "[i].x + uLightK" SET "[i].y * dist + uLightK" SET "[i].z * dist * dist, 0.0, 1.0);\n"
#endif
#define PC_GX_LIGHT_LOOP(TYPE, NAME, COUNT, SET, WEIGHT) \
    TYPE " " NAME "(vec3 N, vec4 wp) {\n" \
    "    " TYPE " sum = " TYPE "(0.0);\n" \
    "    for (int i = 0; i < " COUNT "; i++) {\n" \
    "        vec3 Ld = uLightPos" SET "[i].xyz - wp.xyz;\n" \
    "        float dist = length(Ld);\n" \
    "        vec3 L = Ld / max(dist, 0.001);\n" \
    "        float diff = max(dot(N, L), 0.0);\n" \
    "        if (uLightK" SET "[i].w > 0.5) {\n" \
    PC_GX_LIGHT_ATTN(SET) \
    "        }\n" \
    "        sum += diff * " WEIGHT ";\n" \
    "    }\n" \
    "    return sum;\n" \
    "}\n"

// Ecuación de iluminación de GX (canales 0 y 1 y el alfa del canal 0),
// compartida por el shader de vértices (modo original, por vértice) y por los
// de fragmento (modo por píxel: misma ecuación con la normal interpolada). Los
// uniforms se declaran en ambas etapas con el mismo nombre y tipo, así que el
// programa los comparte.
//
// Es la versión de Pikmin 2 del módulo de Open Nectar: con
// PIKMIN2_GX_LIGHT_ATTN evalúa los focos como el hardware (cuadrática angular
// entre cuadrática de distancia), que Pikmin 2 usa en el título y en las luces
// de los mapas.
static const char* kGxLightingGlsl =
    "uniform int uNumLights;\n"
    "uniform vec4 uLightPos[4];\n"
    "uniform vec4 uLightColor[4];\n"
    "uniform vec4 uLightK[4];\n"     // distance attenuation k0,k1,k2,enabled
#ifdef PIKMIN2_GX_LIGHT_ATTN
    "uniform vec4 uLightDir[4];\n"   // spot axis as GXInitLightDir stored it
    "uniform vec4 uLightA[4];\n"     // angular attenuation a0,a1,a2
    "uniform vec4 uLightDir1[4];\n"
    "uniform vec4 uLightA1[4];\n"
#endif
    "uniform vec4 uAmbColor;\n"
    "uniform int uChan0En;\n"
    "uniform int uChan1En;\n"
    "uniform int uChan0AttnFn;\n"  // GXAttnFn: 0=SPEC, 1=SPOT, 2=NONE
    "uniform int uChan1AttnFn;\n"
    "uniform int uNumLights1;\n"
    "uniform vec4 uLightPos1[4];\n"
    "uniform vec4 uLightColor1[4];\n"
    "uniform vec4 uLightK1[4];\n"
    "uniform vec4 uAmbColor1;\n"
    "uniform vec4 uSpecHalf1;\n"   // specular half-vector for channel 1
    "uniform vec4 uSpecAttn1;\n"   // specular a0,a1,a2 quadratic coefficients
    // GX lights the alpha of channel 0 separately (GX_ALPHA0 has its own
    // enable, light mask and attenuation). J3D materials use it for e.g.
    // Olimar's helmet: alpha = N.L of the main light, so the glass is only
    // opaque where it is lit. Without it the raster alpha is the flat
    // material alpha and the helmet turns into a white shell.
    "uniform int uNumLightsA;\n"
    "uniform int uChanA0En;\n"
    "uniform int uChanA0AttnFn;\n"
    "uniform float uAmbAlpha0;\n"
    "uniform vec4 uLightPosA[4];\n"
    "uniform vec4 uLightAlphaA;\n"
    "uniform vec4 uLightKA[4];\n"
#ifdef PIKMIN2_GX_LIGHT_ATTN
    "uniform vec4 uLightDirA[4];\n"
    "uniform vec4 uLightAA[4];\n"
#endif
    PC_GX_LIGHT_LOOP("vec3", "gxDoLights0", "uNumLights", "", "uLightColor[i].rgb")
    PC_GX_LIGHT_LOOP("vec3", "gxDoLights1", "uNumLights1", "1", "uLightColor1[i].rgb")
    PC_GX_LIGHT_LOOP("float", "gxDoLightsA", "uNumLightsA", "A",
                     "((i == 0) ? uLightAlphaA.x : (i == 1) ? uLightAlphaA.y : (i == 2) ? uLightAlphaA.z : uLightAlphaA.w)")
    // Canal 0: ambiente + difusa. vec3(-1) = canal apagado (el fragmento usa
    // el color base tal cual).
    "vec3 gxLit0(vec3 N, vec4 wp) {\n"
    "    if (uChan0En == 0) return vec3(-1.0);\n"
    "    return clamp(uAmbColor.rgb + gxDoLights0(N, wp), 0.0, 1.0);\n"
    "}\n"
    // Canal 1: ambiente + difusa o, con GX_AF_SPEC (0), especular GX: cociente
    // de dos cuadráticas en N.H (ángulo entre distancia). GX_AF_SPEC es 0; 2 es
    // GX_AF_NONE. Pasar la misma luz también por la difusa contaría COLOR1 dos
    // veces y saturaría de blanco los materiales especulares.
    "vec3 gxLit1(vec3 N, vec4 wp) {\n"
    "    if (uChan1En == 0) return vec3(-1.0);\n"
    "    vec3 spec1 = vec3(0.0);\n"
    "    if (uChan1AttnFn == 0 && uNumLights1 > 0) {\n"
    "        float cosT = max(dot(N, normalize(uSpecHalf1.xyz)), 0.0);\n"
    "        vec3 quad = vec3(1.0, cosT, cosT * cosT);\n"
    "        float num = max(0.0, dot(uSpecAttn1.xyz, quad));\n"
    "        float den = dot(uLightK1[0].xyz, quad);\n"
    "        float att = (den > 1e-5) ? clamp(num / den, 0.0, 1.0) : 0.0;\n"
    "        spec1 = att * uLightColor1[0].rgb;\n"
    "    }\n"
    "    vec3 diffuse1 = (uChan1AttnFn == 0) ? vec3(0.0) : gxDoLights1(N, wp);\n"
    "    return clamp(uAmbColor1.rgb + diffuse1 + spec1, 0.0, 1.0);\n"
    "}\n"
    // Alfa del canal 0. -1 = canal apagado.
    "float gxLitA0(vec3 N, vec4 wp) {\n"
    "    if (uChanA0En == 0) return -1.0;\n"
    "    float litA = uAmbAlpha0;\n"
    "    if (uChanA0AttnFn == 0) {\n"
    "        if (uNumLightsA > 0) {\n"
    "            float cosT = max(dot(N, normalize(uSpecHalf1.xyz)), 0.0);\n"
    "            vec3 quad = vec3(1.0, cosT, cosT * cosT);\n"
    "            float num = max(0.0, dot(uSpecAttn1.xyz, quad));\n"
    "            float den = dot(uLightKA[0].xyz, quad);\n"
    "            litA += ((den > 1e-5) ? clamp(num / den, 0.0, 1.0) : 0.0) * uLightAlphaA.x;\n"
    "        }\n"
    "    } else {\n"
    "        litA += gxDoLightsA(N, wp);\n"
    "    }\n"
    "    return clamp(litA, 0.0, 1.0);\n"
    "}\n";
#undef PC_GX_LIGHT_LOOP
#undef PC_GX_LIGHT_ATTN

// Fragmento: entradas y selector por píxel. Con uPerPixel a 0 se usa el
// valor interpolado del vértice (vLit*), es decir, el aspecto original.
static const char* kGxLightingFragGlsl =
    "in vec3 vWorldPos;\n"
    "in vec3 vNormal;\n"
    "uniform int uPerPixel;\n"
    // Entradas A/B/C del TEV: el hardware las lee como 8 bits sin signo del
    // registro S10 (Dolphin hace lo mismo). Portado de Open Nectar (agua).
    "float tevU8(float v) { return mod(floor(v * 255.0 + 0.5), 256.0) / 255.0; }\n"
    "vec3 tevU8(vec3 v) { return mod(floor(v * 255.0 + 0.5), vec3(256.0)) / 255.0; }\n"
    "vec4 tevU8(vec4 v) { return vec4(tevU8(v.rgb), v.a); }\n"
    "vec3 gxPixelLit0(vec3 lit) { return (uPerPixel != 0 && lit.x >= -0.5) ? gxLit0(normalize(vNormal), vec4(vWorldPos, 1.0)) : lit; }\n"
    "vec3 gxPixelLit1(vec3 lit) { return (uPerPixel != 0 && lit.x >= -0.5) ? gxLit1(normalize(vNormal), vec4(vWorldPos, 1.0)) : lit; }\n";

#endif
