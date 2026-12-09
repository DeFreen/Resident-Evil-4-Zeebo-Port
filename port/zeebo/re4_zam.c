/* ARM soft-float replacements for the SH4ZAM entry points used by the game.
 * The recovered SDK C routines retain the matrix layout and aliasing contract.
 * No SH4 instructions or emulated hardware FPU state are used here. */
#include <dolphin/mtx.h>
#include <stdint.h>
#include <string.h>
#include "re4_kos.h"

extern void re4dc_sincosf(float,float *,float *);
void re4dc_zam_sincosf(float x,float *s,float *c) { re4dc_sincosf(x,s,c); }
void re4dc_zam_MTXConcat(const Mtx a,const Mtx b,Mtx out) { C_MTXConcat(a,b,out); }
void re4dc_zam_MTXMultVec(const Mtx m,const Vec *v,Vec *out) { C_MTXMultVec(m,v,out); }
void re4dc_zam_MTXMultVecSR(const Mtx m,const Vec *v,Vec *out) { C_MTXMultVecSR(m,v,out); }
u32 re4dc_zam_MTXInverse(const Mtx m,Mtx out) { return C_MTXInverse(m,out); }
void re4dc_zam_MTXRotRad(Mtx m,char axis,float r) { C_MTXRotRad(m,axis,r); }
void re4dc_zam_MTXRotAxisRad(Mtx m,const Vec *axis,float r) { C_MTXRotAxisRad(m,axis,r); }
float re4dc_zam_VECDotProduct(const Vec *a,const Vec *b) { return C_VECDotProduct(a,b); }
float re4dc_zam_VECSquareMag(const Vec *v) { return v->x*v->x+v->y*v->y+v->z*v->z; }
float re4dc_zam_VECMag(const Vec *v) { return C_VECMag(v); }
void re4dc_zam_VECNormalize(const Vec *v,Vec *out) { C_VECNormalize(v,out); }
void re4dc_zam_VECCrossProduct(const Vec *a,const Vec *b,Vec *out) { C_VECCrossProduct(a,b,out); }
float re4dc_zam_VECSquareDistance(const Vec *a,const Vec *b) {
    const float x=a->x-b->x,y=a->y-b->y,z=a->z-b->z;
    return x*x+y*y+z*z;
}
float re4dc_zam_VECDistance(const Vec *a,const Vec *b) { return C_VECDistance(a,b); }

/* XMTRX is private to each cooperative KOS task. A yield between load and
 * point/dir must not borrow another task's matrix. No dynamic TLS allocation. */
static Mtx *current_matrix(void) {
    return &thd_get_current()->matrix;
}
void re4dc_zam_xm_load(const Mtx m) {
    Mtx *state=current_matrix();
    memcpy(*state,m,sizeof(Mtx));
}
void re4dc_zam_xm_point(const Vec *v,Vec *out) {
    Mtx *state=current_matrix();C_MTXMultVec((const f32 (*)[4])*state,v,out);
}
void re4dc_zam_xm_dir(const Vec *v,Vec *out) {
    Mtx *state=current_matrix();C_MTXMultVecSR((const f32 (*)[4])*state,v,out);
}

static int batch_bounds(const Mtx m,const void *src,unsigned sb,unsigned ss,
                        void *dst,unsigned db,unsigned ds,unsigned n) {
    uintptr_t a=(uintptr_t)src,b=(uintptr_t)dst,ma=(uintptr_t)m;
    uintptr_t su,du;
    if(!m||!src||!dst||!n||n>100||ss<sizeof(Vec)||ds<sizeof(Vec)||
       ((ma|a|b|ss|ds)&3))return 0;
    if(n>1 && (ss>(UINTPTR_MAX-sizeof(Vec))/(n-1)||ds>(UINTPTR_MAX-sizeof(Vec))/(n-1)))return 0;
    su=(uintptr_t)(n-1)*ss+sizeof(Vec);du=(uintptr_t)(n-1)*ds+sizeof(Vec);
    if(su>sb||du>db||a>UINTPTR_MAX-su||b>UINTPTR_MAX-du||ma>UINTPTR_MAX-sizeof(Mtx))return 0;
    if((ma<a+su&&a<ma+sizeof(Mtx))||(ma<b+du&&b<ma+sizeof(Mtx)))return 0;
    if(a<b+du&&b<a+su&&!(a==b&&ss==ds))return 0;
    return 1;
}
int re4dc_zam_xm_points14_scalar(const Mtx m,const void *src,unsigned sb,unsigned ss,
                                void *dst,unsigned db,unsigned ds,unsigned n) {
    unsigned i;if(!batch_bounds(m,src,sb,ss,dst,db,ds,n))return 0;
    for(i=0;i<n;++i)C_MTXMultVec(m,(const Vec *)((const char *)src+i*ss),(Vec *)((char *)dst+i*ds));
    return 1;
}
int re4dc_zam_xm_points14(const Mtx m,const void *src,unsigned sb,unsigned ss,
                         void *dst,unsigned db,unsigned ds,unsigned n) {
    return re4dc_zam_xm_points14_scalar(m,src,sb,ss,dst,db,ds,n);
}
