#include "panel_core.h"
#include <math.h>
#include <stddef.h>

double pl_pt1000_r(double t) {
    return 1000*(1+3.9083e-3*t-5.775e-7*t*t+(t<0?-4.183e-12*(t-100)*t*t*t:0));
}
double pl_pt1000_t(double r) {
    double lo=-50, hi=120;
    if (!isfinite(r)||r<pl_pt1000_r(lo)||r>pl_pt1000_r(hi)) return NAN;
    for (unsigned i=0;i<40;i++) {
        double mid=(lo+hi)/2;
        if (pl_pt1000_r(mid)<r) lo=mid; else hi=mid;
    }
    return (lo+hi)/2;
}
double pl_divider_r(double top,double v,double rail) {
    return isfinite(v)&&isfinite(rail)&&top>0&&v>0&&rail>v ? top*v/(rail-v):NAN;
}
double pl_ntc_t(double r,const double *temps,const double *ohms,unsigned n) {
    if(n<2||!isfinite(r)||r>ohms[0]||r<ohms[n-1]||r<=0) return NAN;
    for(unsigned i=1;i<n;i++) if(r>=ohms[i]) {
        double f=log(r/ohms[i-1])/log(ohms[i]/ohms[i-1]);
        return temps[i-1]+f*(temps[i]-temps[i-1]);
    }
    return NAN;
}
bool pl_model_valid(const pl_model_t *m) {
    return m && isfinite(m->p_stc)&&m->p_stc>=1&&m->p_stc<=1000 &&
      isfinite(m->gamma)&&m->gamma>=-.01&&m->gamma<=0 &&
      isfinite(m->gain)&&m->gain>=.5&&m->gain<=1.5 &&
      isfinite(m->low_light_k)&&fabs(m->low_light_k)<=.5 &&
      isfinite(m->cell_delta)&&fabs(m->cell_delta)<=15;
}
pl_model_result_t pl_model(const pl_model_t *m,double g,double t,double p,bool running) {
    pl_model_result_t r={NAN,NAN,NAN,NAN,NAN};
    if(!pl_model_valid(m)||!isfinite(t)||t< -40||t>100) return r;
    r.factor=1+m->gamma*(t+m->cell_delta-25);
    if(r.factor<=0) { r.factor=NAN; return r; }
    if(isfinite(p)) r.normalized=p/r.factor;
    if(!isfinite(g)||g<0||g>1600) return r;
    double x=g/1000, ll=x<1?1+m->low_light_k*(1-x):1;
    r.expected=fmax(0,m->p_stc*x*r.factor*ll*m->gain);
    if(running&&isfinite(p)) {
        r.deviation=p-r.expected;
        if(r.expected>=20) r.ratio=p/r.expected;
    }
    return r;
}
double pl_irradiance(double counts,double dark,double sensitivity,double alpha,double t) {
    double f=1+alpha*(t-25);
    if(!isfinite(counts)||!isfinite(dark)||!isfinite(sensitivity)||sensitivity<=0||
       !isfinite(f)||f<=0) return NAN;
    return (counts-dark)/(sensitivity*f);
}
static void add(uint64_t *total,double *frac,double amount) {
    double q=amount+*frac;
    if (!isfinite(q)||q<0) return;
    if(q>=(double)(UINT64_MAX-*total)) {*total=UINT64_MAX;*frac=0;return;}
    uint64_t whole=(uint64_t)q; *total+=whole; *frac=q-(double)whole;
}
void pl_counter_break(pl_counter_t *c) {c->previous_valid=false;}
void pl_integrate(pl_counter_t *c,int64_t now,double v,bool valid,int64_t limit) {
    valid=valid&&isfinite(v);
    if(c->initialized&&now>c->previous_us){
        int64_t dt=now-c->previous_us;
        if(valid&&c->previous_valid&&dt<=limit){
            double a=c->previous,b=v, scale=(double)dt/3600.0;
            double pos=0,neg=0;
            if(a>=0&&b>=0) pos=(a+b)*.5*scale;
            else if(a<=0&&b<=0) neg=-(a+b)*.5*scale;
            else { double f=fabs(a)/(fabs(a)+fabs(b));
                double x=fabs(a)*.5*f*scale,y=fabs(b)*.5*(1-f)*scale;
                if(a>0){pos=x;neg=y;}else{neg=x;pos=y;} }
            add(&c->forward,&c->f_fraction,pos);add(&c->reverse,&c->r_fraction,neg);
            c->valid_us+=(uint64_t)dt;
        }else c->gap_us+=(uint64_t)dt;
    }
    if(c->initialized&&now<=c->previous_us) return;
    c->previous_us=now;c->previous=v;c->previous_valid=valid;c->initialized=true;
}
void pl_actuator_command(pl_actuator_t *a,bool off,uint32_t id,int64_t now,unsigned lease_s) {
    if(off&&(lease_s<30||lease_s>600))return;
    if(a->off!=off){a->off=off;a->changed_us=now;a->evidence_us=0;a->feedback=PL_TRANSITION;}
    a->command_id=id;a->lease_end_us=off?now+(int64_t)lease_s*1000000:0;
}
void pl_actuator_tick(pl_actuator_t *a,int64_t now,bool pgood,bool valid,double vdc,double drain,double i) {
    if(a->off&&(!pgood||now>=a->lease_end_us)) pl_actuator_command(a,false,a->command_id,now,0);
    if(!pgood||!valid||!isfinite(vdc)||!isfinite(drain)||!isfinite(i)||vdc<18){
        a->evidence_us=0;a->feedback=PL_UNKNOWN;return;
    }
    int64_t elapsed=now-a->changed_us;
    if(elapsed<100000){a->feedback=PL_TRANSITION;return;}
    bool ok=a->off?(drain>=.35*vdc&&fabs(i)<=.15):(drain<=fmax(.2,.02*vdc)&&drain>=0);
    if(ok){
        if(!a->evidence_us)a->evidence_us=now;
        a->feedback=now-a->evidence_us>=500000?(a->off?PL_OFF_PLAUSIBLE:PL_ON_PLAUSIBLE):PL_TRANSITION;
    }else {
        a->evidence_us=0;
        a->feedback=elapsed>=3000000?PL_MISMATCH:PL_TRANSITION;
    }
}
const char *pl_feedback_name(pl_feedback_t f) {
    switch(f){case PL_ON_PLAUSIBLE:return "on_plausible";case PL_OFF_PLAUSIBLE:return "off_plausible";
    case PL_MISMATCH:return "mismatch";case PL_TRANSITION:return "transition";default:return "unknown";}
}
uint32_t pl_crc32(const void *ptr,unsigned n) {
    const uint8_t *p=ptr;uint32_t c=~0u;
    while(n--){c^=*p++;for(unsigned i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}
    return ~c;
}
