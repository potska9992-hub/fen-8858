// нагреватель -> воздух у термопары -> датчик
struct Plant{double K=750,tau=6,lag=1.0,dead=0.3;double body=0,Tb=25,tb=60,noise=0;double Th=25,Tc=25,off=0;double q[2000];int qi=0;bool dead_heater=false,stuck=false,brk=false;
 void step(){int f=fanNow>0?1:0;double fl=f?0.45+0.55*(fanNow/144.0):0.06;bool on=(DW[5]||stuck)&&!dead_heater;
  // с обдувом: установившаяся K/fl*0.8, без обдува остывает медленно
  double P=on?K/tau:0;Th+=(P-(Th-25-body*(Tb-25))*(f?fl*1.25:0.05)/tau)*0.001;Tb+=(Th-Tb)/tb*0.001;q[qi]=Th;int di=(int)(dead*1000);double Td=q[(qi-di+2000)%2000];qi=(qi+1)%2000;Tc+=(Td-Tc)/lag*0.001;
  if(DW[5]&&!f)abort();}
 double mv(){return brk?1100:(Tc-25)*1.65;}
};
static Plant pl;static unsigned rs=1;
int analogRead(int){rs=rs*1103515245+12345;int n=(int)((rs>>16)%5)-2;double v=pl.mv()*1.024+n;if(pl.noise>0){double g=0;for(int i=0;i<4;i++){rs=rs*1103515245+12345;g+=((rs>>16)&1023)/1023.-.5;}v+=g*1.73*pl.noise*1.65;}return v<0?0:v>1023?1023:(int)(v+.5);}
void ru(int n){while(n--){loop();MS++;RTCV+=152;pl.step();}}
void tap(int p,int ms){PIN[p]=0;ru(ms);PIN[p]=1;ru(60);}
void boot(bool hand){for(int&p:PIN)p=1;PIN[16]=hand;setup();ru(200);assert(mode==M_MAIN);}
