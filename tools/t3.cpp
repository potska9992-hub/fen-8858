#include "sim.cpp"
#include "plant.h"
int main(){for(int i=0;i<2000;i++)pl.q[i]=25;boot(false);parDef();
struct{const char*n;double K,tau,lag,dead,body,tb,noise;}M[]={{"ТВОЙ",560,8,1.4,1.0,.6,20,8},{"как в тесте",1067,9.6,1.4,1.0,0,60,0},{"греется корпус",820,8.5,1.4,1.0,.24,45,8},{"сильный прогрев",700,8.5,1.6,1.2,.36,70,8}};
for(auto&m:M){pl.K=m.K;pl.tau=m.tau;pl.lag=m.lag;pl.dead=m.dead;pl.body=m.body;pl.tb=m.tb;pl.noise=m.noise;fprintf(stderr,"%s\n",m.n);
for(int F:{5,10})for(int T:{150,300,400,450}){mode=M_MAIN;err=0;on=true;waitStand=false;asleep=false;temp=T;fan=F;PIN[16]=0;ru(500);int s=0;while(blow&&s++<900)ru(1000);ru(120000);PIN[16]=1;double mx=0;int rr=0,rd=0,pk=0,la=0;double mr=0,mn=999;READY=0;double av=pl.Tc;for(int i=0;i<150000;i++){ru(1);av+=(pl.Tc-av)*.001;if(pl.Tc>mx){mx=pl.Tc;pk=i;}if(!rr&&pl.Tc>T-5)rr=i;if(!rd&&READY)rd=i;if(rd&&pl.Tc>mr)mr=pl.Tc;if(rr&&av>T+3)la=i;if(rr&&i>pk&&i>rr+3000&&pl.Tc<mn)mn=pl.Tc;}double sum=0;for(int i=0;i<20000;i++){ru(1);sum+=pl.Tc;}
{temp=T-50;double m=999;for(int i=0;i<90000;i++){ru(1);m=fmin(m,pl.Tc);}fprintf(stderr,"[убавил на 50: провал %+.0f] ",m-T+50);}
fprintf(stderr," обдув %2d цель %d: дошёл %2d с, макс %+3.0f, спустился до +3 к %3d с, мин потом %+3.0f, сигнал %2d с и после него %+3.0f, в конце %+.1f, err %d\n",F,T,rr/1000,mx-T,la/1000,mn-T,rd/1000,mr-T,sum/20000-T,err);}}}
