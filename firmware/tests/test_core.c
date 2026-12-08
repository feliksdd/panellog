#include "panel_core.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static void near(double a,double b,double tolerance){assert(isfinite(a)&&fabs(a-b)<=tolerance);}
int main(void){
    double temps[]={-50,-20,0,25,60,85,120};
    for(unsigned i=0;i<sizeof temps/sizeof *temps;i++)near(pl_pt1000_t(pl_pt1000_r(temps[i])),temps[i],1e-7);
    assert(isnan(pl_pt1000_t(0)));assert(isnan(pl_pt1000_t(3000)));
    near(pl_divider_r(14700,3.3*1000/15700,3.3),1000,1e-9);
    assert(isnan(pl_divider_r(14700,3.3,3.3)));
    double t[]={0,25,50},r[]={30000,10000,4000};
    near(pl_ntc_t(10000,t,r,3),25,1e-9);
    near(pl_ntc_t(sqrt(30000.*10000),t,r,3),12.5,1e-9);
    pl_model_t m={400,-.0033,1,-.0234375,0};
    near(pl_model(&m,1000,25,400,true).expected,400,.01);
    near(pl_model(&m,200,25,78.5,true).expected,78.5,.01);
    near(pl_model(&m,800,45,300,true).expected,297.479,.01);
    assert(isnan(pl_model(&m,NAN,25,100,true).expected));
    assert(isnan(pl_model(&m,800,45,0,false).ratio));
    near(pl_model(&m,0,25,0,true).expected,0,.01);
    near(pl_irradiance(7500.8,0,7.5008,.000452,25),1000,.01);
    near(pl_irradiance(4500.48,0,7.5008,.000452,60),590.66,.1);
    pl_counter_t c={0};
    for(int i=0;i<=100;i++)pl_integrate(&c,i*100000LL,400,true,500000);
    near(c.forward+c.f_fraction,1111111.111,.01);assert(c.reverse==0);
    pl_integrate(&c,12000000,400,true,500000);assert(c.gap_us==2000000);
    pl_counter_break(&c);uint64_t before=c.forward;
    pl_integrate(&c,12100000,400,true,500000);assert(c.forward==before);
    c=(pl_counter_t){0};pl_integrate(&c,0,-100,true,2000000);pl_integrate(&c,1000000,100,true,2000000);
    near(c.forward+c.f_fraction,6944.444,.01);near(c.reverse+c.r_fraction,6944.444,.01);
    c=(pl_counter_t){0};pl_integrate(&c,0,10,true,400000000);pl_integrate(&c,360000000,10,true,400000000);assert(c.forward==1000000);
    pl_actuator_t a={0};
    pl_actuator_tick(&a,100000,false,true,30,0,5);assert(a.feedback==PL_UNKNOWN&&!a.off);
    pl_actuator_command(&a,true,1,1000000,120);assert(a.off);
    pl_actuator_tick(&a,1100000,true,true,30,15,0.01);
    pl_actuator_tick(&a,1600000,true,true,30,15,0.01);assert(a.feedback==PL_OFF_PLAUSIBLE);
    pl_actuator_command(&a,true,2,2000000,120);assert(a.changed_us==1000000);
    pl_actuator_tick(&a,122000000,true,true,30,0,5);assert(!a.off);
    pl_actuator_command(&a,true,3,123000000,120);
    pl_actuator_tick(&a,123050000,false,true,30,15,0);assert(!a.off&&a.feedback==PL_UNKNOWN);
    pl_actuator_command(&a,true,4,124000000,120);
    pl_actuator_tick(&a,127000000,true,true,30,0,5);assert(a.feedback==PL_MISMATCH);
    assert(pl_crc32("123456789",9)==0xcbf43926);
    puts("PanelLog core: all assertions passed");return 0;
}
