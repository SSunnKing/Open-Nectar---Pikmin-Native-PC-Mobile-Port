#ifndef PC_GX_TEXGEN_H
#define PC_GX_TEXGEN_H

// Generación de coordenadas desde la posición (GX_TG_POS), compartida por
// pc_gfx.cpp y su shader de vértices.
//
// En GX los índices 0..29 son matrices de posición y desde el 30
// (GX_TEXMTX0) matrices de textura. J3D usa los primeros para proyectar la
// pantalla sobre un modelo con esqueleto (el cuerpo del Waterwraith): la
// generación recibe el vértice en espacio de cámara.

// Valores de uTcMode. El 18 queda fuera de los demás: 11..17 son las
// coordenadas encadenadas y 15 también la proyección precalculada.
#define PC_GX_TEXGEN_POS 1
#define PC_GX_TEXGEN_POS_EYE 18

// Modo según el registro de índice de matriz de la generación.
static inline int pc_gx_pos_texgen_mode(unsigned mtxIdx)
{
	return mtxIdx < 30 ? PC_GX_TEXGEN_POS_EYE : PC_GX_TEXGEN_POS;
}

// ¿La generación lee la posición en espacio de cámara? El índice del vértice
// (TEXnMTXIDX, -1 si no lleva) manda sobre el registro. El mismo texto se
// compila como C++ (para el test) y como GLSL.
#define PC_GX_TEXGEN_READS_EYE_POS                                                \
	bool gxTexgenReadsEyePos(int mode, int vIdx)                                  \
	{                                                                             \
		return (mode == PC_GX_TEXGEN_POS || mode == PC_GX_TEXGEN_POS_EYE)         \
		    && (vIdx >= 0 ? vIdx < 30 : mode == PC_GX_TEXGEN_POS_EYE);            \
	}
#define PC_GX_TEXGEN_STR2(...) #__VA_ARGS__
#define PC_GX_TEXGEN_STR(...) PC_GX_TEXGEN_STR2(__VA_ARGS__)

static inline PC_GX_TEXGEN_READS_EYE_POS

#define PC_GX_TEXGEN_READS_EYE_POS_GLSL PC_GX_TEXGEN_STR(PC_GX_TEXGEN_READS_EYE_POS) "\n"

#endif
