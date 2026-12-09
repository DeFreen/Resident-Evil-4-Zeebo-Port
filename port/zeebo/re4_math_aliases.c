/* PowerPC paired-single SDK entry points backed by the portable C bodies.
   The BREW ARM target has no PowerPC paired-single instruction path. */
#include <dolphin/mtx.h>

void PSMTXIdentity(Mtx m) { C_MTXIdentity(m); }
void PSMTXCopy(const Mtx src, Mtx dst) { C_MTXCopy(src, dst); }
void PSMTXConcat(const Mtx a, const Mtx b, Mtx ab) { C_MTXConcat(a, b, ab); }
void PSMTXTranspose(const Mtx src, Mtx dst) { C_MTXTranspose(src, dst); }
u32 PSMTXInverse(const Mtx src, Mtx dst) { return C_MTXInverse(src, dst); }
void PSMTXRotRad(Mtx m, char axis, f32 angle) { C_MTXRotRad(m, axis, angle); }
void PSMTXRotAxisRad(Mtx m, const Vec *axis, f32 angle) { C_MTXRotAxisRad(m, axis, angle); }
void PSMTXTrans(Mtx m, f32 x, f32 y, f32 z) { C_MTXTrans(m, x, y, z); }
void PSMTXTransApply(const Mtx src, Mtx dst, f32 x, f32 y, f32 z) { C_MTXTransApply(src, dst, x, y, z); }
void PSMTXScale(Mtx m, f32 x, f32 y, f32 z) { C_MTXScale(m, x, y, z); }
void PSMTXQuat(Mtx m, const Quaternion *q) { C_MTXQuat(m, q); }
void PSMTXMultVec(const Mtx m, const Vec *src, Vec *dst) { C_MTXMultVec(m, src, dst); }
void PSMTXMultVecArray(const Mtx m, const Vec *src, Vec *dst, u32 count) { C_MTXMultVecArray(m, src, dst, count); }
void PSMTXMultVecSR(const Mtx m, const Vec *src, Vec *dst) { C_MTXMultVecSR(m, src, dst); }

void PSMTX44Identity(Mtx44 m) { C_MTX44Identity(m); }
void PSMTX44Copy(const Mtx44 src, Mtx44 dst) { C_MTX44Copy(src, dst); }
void PSMTX44MultVec(const Mtx44 m, const Vec *src, Vec *dst) {
    Vec transformed;
    f32 w;

    /* The 3DS source keeps this C implementation beside PPC assembly, but
       that file is not part of the Zeebo source list. Keep the same math here. */
    transformed.x = m[0][0] * src->x + m[0][1] * src->y + m[0][2] * src->z + m[0][3];
    transformed.y = m[1][0] * src->x + m[1][1] * src->y + m[1][2] * src->z + m[1][3];
    transformed.z = m[2][0] * src->x + m[2][1] * src->y + m[2][2] * src->z + m[2][3];
    w = m[3][0] * src->x + m[3][1] * src->y + m[3][2] * src->z + m[3][3];
    w = 1.0f / w;

    dst->x = transformed.x * w;
    dst->y = transformed.y * w;
    dst->z = transformed.z * w;
}

void PSVECAdd(const Vec *a, const Vec *b, Vec *out) { C_VECAdd(a, b, out); }
void PSVECCrossProduct(const Vec *a, const Vec *b, Vec *out) { C_VECCrossProduct(a, b, out); }
f32 PSVECDistance(const Vec *a, const Vec *b) { return C_VECDistance(a, b); }
f32 PSVECDotProduct(const Vec *a, const Vec *b) { return C_VECDotProduct(a, b); }
f32 PSVECMag(const Vec *v) { return C_VECMag(v); }
void PSVECNormalize(const Vec *src, Vec *dst) { C_VECNormalize(src, dst); }

__attribute__((weak)) void PSMTXReorder(const Mtx src, ROMtx dst) {
    unsigned row, column;
    for (row = 0; row < 4; ++row)
        for (column = 0; column < 3; ++column)
            dst[row][column] = src[column][row];
}
