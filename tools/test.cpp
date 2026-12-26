#include "sim.cpp"
#include "plant.h"
FILE*o;int shots=0;void shot(){fwrite(buf,1,512,o);shots++;}
#define T(n) fprintf(stderr,"ok %s\n",n)
int waitBlow(int mxs){int s=0;while(blow&&s<mxs){ru(1000);s++;}return s;}
int main(){o=fopen("scr.bin","wb");for(int i=0;i<2000;i++)pl.q[i]=25;pl.K=750;
 // запись тестовой прошивки: 320 градусов, обдув 7
 EEPROM.m[320]=0xA5;EEPROM.m[321]=64;EEPROM.m[322]=7;EEPROM.m[323]=0xA5^64^7^0x3C;
 boot(false);assert(temp==320&&fan==7&&!heating&&!blow&&par[P_KP]==40&&fanTab[1]==29);shot();T("запуск на стойке, перенос настроек");
 int b=BEEPS;ru(170000);assert(!asleep);ru(15000);assert(asleep&&BEEPS==b&&LONGB==1);T("сон через 3 мин, один длинный сигнал");
 tap(2,80);assert(!asleep&&temp==320&&edit==0);T("первое нажатие только будит");
 // снятие
 PIN[16]=1;int t=0;while(!DW[5]&&t<5000){ru(1);t++;}printf("%d",t);assert(heating&&t>2000&&t<3500);T("нагрев не раньше разгона 2 с");
 ru(4000);shot();ru(60000);assert(fabs(pl.Tc-320)<4&&!err&&READY==3);shot();T("держит 320");
 tap(2,80);ru(320);shot();assert(edit==1&&temp==325);ru(2300);assert(edit==0&&savedTemp==325);tap(4,80);assert(edit==2);ru(320);shot();for(int i=0;i<5;i++)tap(0,80);assert(fan==5&&fanWork()==5);ru(2500);assert(edit==0);T("правка температуры и обдува, ниже 5 при 325 нельзя");
 PIN[2]=0;ru(4000);PIN[2]=1;assert(temp==450);ru(1000);PIN[0]=0;ru(1400);PIN[0]=1;printf(" t%d",temp);ru(3000);T("удержание");
 temp=325;ru(20000);ru(40000);READY=0;ru(20000);assert(READY==0);temp=350;ru(60000);assert(READY==3);temp=325;ru(20000);T("сигнал готовности один раз на каждую температуру");
 // стойка
 PIN[16]=0;t=0;while(DW[5]&&t<200){ru(1);t++;}ru(700);assert(!heating&&!DW[5]&&blow&&fanNow==144);for(int i=0;i<3000;i++){ru(1);assert(!DW[5]);}shot();
 int s=waitBlow(400);fprintf(stderr,"остыл за %d с до %.0f\n",s,pl.Tc);assert(!blow&&pl.Tc<76&&pl.Tc>60&&s<180);ru(1000);assert(!asleep);T("стойка: нагрев снят, дует на 10 до 75");
 // выключение в руке
 PIN[16]=1;ru(25000);assert(heating);tap(4,1200);assert(!on&&!heating&&blow&&!DW[5]);waitBlow(400);assert(!blow);ru(200);shot();ru(7000);assert(asleep);tap(4,1200);assert(on&&heating);ru(25000);assert(pl.Tc>300);T("Setup 1 с: выкл с остыванием, вкл из темноты");
 // обрыв
 pl.brk=true;ru(300);assert(err==E_BREAK&&!heating&&!DW[5]&&blow);shot();ru(520);shot();ru(20000);b=BEEPS;ru(10000);assert(BEEPS>=b+3);tap(2,80);b=BEEPS;ru(12000);assert(BEEPS==b);tap(4,1200);assert(err==E_BREAK);pl.brk=false;ru(500);tap(4,1200);assert(!err&&waitStand&&!heating);ru(300);shot();tap(4,80);assert(heating);T("обрыв термопары, сброс, сам не греет");
 PIN[16]=0;ru(200);waitBlow(400);
 // не греет
 pl.dead_heater=true;PIN[16]=1;t=0;while(!err&&t<60){ru(1000);t++;}fprintf(stderr,"не греет: через %d с\n",t);assert(err==E_NOHEAT&&t<25);assert(!DW[5]);pl.dead_heater=false;tap(4,1200);assert(!err);PIN[16]=0;ru(200);waitBlow(400);T("не греет");
 // симистор пробит
 PIN[16]=1;ru(20000);pl.stuck=true;PIN[16]=0;t=0;while(!err&&t<120){ru(1000);t++;}fprintf(stderr,"пробой: код %d через %d с, T %.0f\n",err,t,pl.Tc);assert(err==E_STUCK||err==E_HOT);assert(blow&&!DW[5]);pl.stuck=false;ru(60000);tap(4,1200);assert(!err);T("симистор пробит");
 // долгое остывание
 waitBlow(400);pl.tau=150;pl.Th=pl.Tc=400;for(double&q:pl.q)q=400;tHeatOff=MS;ru(300);tMin=999;ru(700);assert(blow&&!err);ru(170000);assert(!longCool());ru(15000);if(blow){assert(longCool());b=BEEPS;ru(10000);assert(BEEPS>=b+2);ru(1000);tap(0,80);b=BEEPS;ru(12000);fprintf(stderr,"beeps %d blow %d mute %d T %.0f err %d asleep %d\n",BEEPS-b,blow,longMute,pl.Tc,err,asleep);assert(BEEPS==b&&longMute);T("долгое остывание, заглушено");}else fprintf(stderr,"остыл раньше\n");
 waitBlow(900);pl.tau=6;ru(2000);if(asleep)tap(0,80);
 // включили в сеть в руке
 err=0;fanNow=0;static int once=0;PIN[16]=1;waitStand=true;mode=M_BOOT;tMode=MS;ru(300);assert(mode==M_MAIN&&waitStand&&!heating);ru(30000);assert(!heating&&pl.Tc<85);PIN[16]=0;ru(200);PIN[16]=1;ru(200);assert(heating);T("в сеть в руке: ждёт стойку");
 // перезагрузка кнопками при нагреве
 ru(15000);PIN[0]=PIN[2]=0;ru(1200);assert(mode==M_COUNT&&!heating&&blow&&!DW[5]);PIN[0]=PIN[2]=1;ru(300);shot();assert(mode==M_COUNT);tap(4,80);assert(mode==M_COUNT&&toService);shot();{int tt=temp;tap(0,80);ru(200);assert(mode==M_MAIN&&temp==tt&&edit==0);}T("отсчёт перезагрузки снимает нагрев");
 PIN[16]=0;ru(300);waitBlow(400);
 // зависание loop
 PIN[16]=1;ru(4000);while(!DW[5])ru(1);MS+=400;RTCV+=152*400;heatGuard.f();assert(!DW[5]);T("зависание: нагрев снят таймером");PIN[16]=0;ru(3000);waitBlow(400);
 // сервис
 ru(1000);mode=M_BOOT;tMode=MS;menuSel=0;PIN[4]=0;ru(700);PIN[4]=1;ru(60);assert(mode==M_MENU);for(int i=0;i<3;i++)tap(0,50);assert(menuSel==3);shot();
 pl.Th=pl.Tc=200;for(double&q:pl.q)q=200;tHeatOff=MS;ru(300);tMin=999;ru(200);assert(blow&&fanNow>0&&!DW[5]);T("в сервисе горячий фен остывает");waitBlow(400);
 tap(4,50);assert(mode==M_TMENU);shot();tap(4,50);fprintf(stderr,"mode %d err %d heat %d hand %d pin %d\n",mode,err,heating,inHand,PIN[16]);assert(mode==M_TCAL&&!heating);shot();PIN[16]=1;ru(6000);shot();
 // настоящая температура = 1.1*(показание-25)+25
 for(int k=0;k<4;k++){t=0;while(!tcAsk&&t<200){ru(1000);t++;}assert(tcAsk&&tcStep==k);int real=lround(1.1*(pl.Tc-25)+25);while(tcVal<real)tap(2,50);while(tcVal>real)tap(0,50);if(k==0){ru(500);shot();}fprintf(stderr,"точка %d: %d мин %d с, ввод %d\n",(k+1)*100,t/60,t%60,tcVal);tap(4,50);}
 assert(mode==M_TVIEW&&tcalOwn&&!heating&&!DW[5]);shot();float g=tcCalc((int)(1.65*200*10));fprintf(stderr,"200+25 -> %.1f, надо 245\n",g);assert(fabs(g-245)<4);T("калибровка температуры");
 waitBlow(400);tap(4,50);assert(mode==M_TMENU&&tmSel==4);tcalLoad();assert(tcalOwn);tap(0,50);assert(tmSel==5);shot();tap(4,50);assert(mode==M_TDEF);shot();tap(4,50);assert(!tcalOwn&&tcal[0]==1238);shot();tcalLoad();assert(!tcalOwn);T("заводская калибровка");
 // ПИД на ходу
 PIN[16]=0;ru(200);waitBlow(400);tap(2,50);tap(4,50);assert(mode==M_TMENU&&tmSel==5);for(int i=0;i<4;i++)tap(2,50);assert(tmSel==1);shot();
 int t0=temp,f0=fan;tap(4,50);assert(mode==M_TPID);ru(3000);assert(!heating&&!DW[5]);shot();PIN[16]=1;t=0;while(!DW[5]&&t<5000){ru(1);t++;}assert(t>2000);
 ru(70000);fprintf(stderr,"T %.1f цель %d hit %d\n",pl.Tc,pdT,pdHit);assert(fabs(pl.Tc-pdT)<4&&pdHit);shot();fprintf(stderr,"перебег %.1f при %d\n",pdOver,pdT);
 for(int i=0;i<8;i++)tap(0,50);assert(pdT==t0-40&&pdDir==-1&&!pdHit);ru(40000);assert(pdHit&&fabs(pl.Tc-pdT)<4);ru(320);shot();fprintf(stderr,"вниз: провал %.1f\n",pdOver);assert(pdOver>-8);
 tap(4,50);assert(pdSel==1);for(int i=0;i<9;i++)tap(0,50);assert(pidFan()==(pdT>=300?5:1));ru(15000);assert(fanNow==fanTab[pidFan()]);shot();
 tap(4,50);tap(2,50);assert(par[P_KP]==45);tap(4,50);tap(0,50);assert(par[P_KI]==35);tap(4,50);PIN[2]=0;ru(12000);PIN[2]=1;assert(par[P_KD]==1000);ru(400);shot();PIN[0]=0;ru(12000);PIN[0]=1;assert(par[P_KD]==0);ru(100);tap(2,50);assert(par[P_KD]==5&&mode==M_TPID&&heating);
 assert(temp==t0&&fan==f0);
 PIN[16]=0;t=0;while(DW[5]&&t<200){ru(1);t++;}ru(700);assert(!heating&&!DW[5]&&blow&&fanNow==144&&mode==M_TPID);PIN[16]=1;ru(9000);assert(heating);
 tap(4,1200);assert(mode==M_TMENU&&tmSel==1&&!heating&&!DW[5]);ru(3000);assert(blow&&!DW[5]);parLoad();assert(par[P_KP]==45&&par[P_KI]==35&&par[P_KD]==5&&par[P_TMAX]==450);T("ПИД: правка на ходу и запись");
 tap(4,50);assert(mode==M_TPID);tap(4,50);tap(4,50);tap(2,50);assert(par[P_KP]==50);ru(4000);pl.brk=true;ru(400);assert(mode==M_MAIN&&err==E_BREAK&&!DW[5]&&par[P_KP]==45);pl.brk=false;ru(500);T("ПИД: обрыв снимает нагрев, несохранённое забыто");
 err=0;PIN[16]=0;tmenuStart(5);ru(200);waitBlow(400);tap(4,50);tap(0,50);tap(4,50);assert(par[P_KP]==40&&par[P_KI]==40&&par[P_KD]==40);tap(0,50);assert(dfSel==2);tap(4,50);assert(mode==M_TMENU&&tmSel==5);T("заводской ПИД");
 par[P_KP]=99;par[P_SLEEP]=9;hReset();assert(par[P_KP]==99&&par[P_SLEEP]==3);parDef();parSave();T("сброс со страницы ПИД не трогает");
 // память
 temp=333;fan=4;setSave();par[P_KP]=77;parSave();temp=0;fan=0;parDef();parLoad();setLoad();assert(temp==333&&fan==4&&par[P_KP]==77);uint16_t bad[P_N];memcpy(bad,par,sizeof bad);bad[0]=999;assert(!parOk(bad));T("память");
 uint16_t v3[3];assert(csvIn("1,2,3",v3,3)&&!csvIn("1,2",v3,3)&&!csvIn("1,2,3,4",v3,3)&&!csvIn("1,,3",v3,3)&&!csvIn("-1,2,3",v3,3));T("разбор чисел");
 parDef();temp=320;fan=7;
 // такт
 mode=M_MAIN;err=0;PIN[16]=0;on=true;ru(8000);assert(mode==M_MAIN);RST=0;for(int i=0;i<4000&&mode==M_MAIN;i++){loop();MS++;RTCV+=234;}assert(mode==M_MSG&&lastErr==E_CLOCK&&!DW[5]);T("сбой такта");
 // отсчёт с Setup: после загрузки сервис
 auto cnt5=[&](bool set,bool hold){err=0;mode=M_MAIN;on=true;PIN[16]=0;RST=0;ru(9000);PIN[0]=PIN[2]=0;ru(1200);PIN[0]=PIN[2]=1;ru(500);assert(mode==M_COUNT);if(set){if(hold)PIN[4]=0;else tap(4,80);}ru(6000);assert(RST==1);setup();ru(150);if(!hold)ru(500);};
 cnt5(true,false);assert(mode==M_MENU);T("отсчёт: Setup нажат, после загрузки сервис");
 cnt5(true,true);assert(mode==M_RELEASE);PIN[4]=1;ru(100);assert(mode==M_MENU);T("отсчёт: Setup держат, после загрузки сервис");
 cnt5(false,false);assert(mode==M_MAIN);T("отсчёт без Setup: обычная работа");
 {uint16_t v[P_N+1];parDef();par[P_COOLT]=60;par[P_KP]=77;memcpy(v,par,sizeof par);v[P_N]=sum16(v,P_N,0x5A01);EEPROM.put(PAR_AT,v);parLoad();assert(par[P_COOLT]==80&&par[P_KP]==40);v[P_COOLT]=70;v[P_KP]=20;v[P_N]=sum16(v,P_N,0x5A04);EEPROM.put(PAR_AT,v);parLoad();assert(par[P_COOLT]==70&&par[P_KP]==40&&par[P_KI]==40&&par[P_KD]==40);par[P_COOLT]=60;par[P_KP]=77;parSave();parLoad();assert(par[P_COOLT]==60&&par[P_KP]==77);}T("старая запись: 60 стало 80, ПИД 0,4 один раз");
 mode=M_MAIN;err=0;PIN[16]=0;ru(500);tmenuStart(2);ru(100);tap(0,50);assert(tmSel==3);shot();tap(4,50);assert(mode==M_TCOOL);for(int i=0;i<3;i++)tap(2,50);assert(clVal==75&&par[P_COOLT]==60);shot();PIN[2]=0;ru(3000);PIN[2]=1;ru(50);assert(clVal==100);shot();PIN[0]=0;ru(4000);PIN[0]=1;ru(50);assert(clVal==45&&clHys==5);for(int i=0;i<9;i++)tap(2,50);tap(4,50);assert(mode==M_TCOOL&&clSel==1);for(int i=0;i<3;i++)tap(2,50);assert(clHys==8);shot();PIN[2]=0;ru(3000);PIN[2]=1;ru(50);assert(clHys==10);tap(0,50);tap(0,50);tap(4,1200);assert(mode==M_TMENU&&tmSel==3);shot();parLoad();assert(par[P_COOLH]==8&&par[P_COOLT]==90&&par[P_KP]==77);T("остывание меняется в меню и пишется");
 // калибровка по двум точкам, вторая взята сразу
 parDef();tcalSave(nullptr);waitBlow(600);tmenuStart(0);ru(50);tap(4,50);assert(mode==M_TCAL);PIN[16]=1;t=0;while(!tcAsk&&t<200){ru(1000);t++;}assert(tcAsk);{int real=lround(1.1*(tcCalc(tcAvg)-25)+25);while(tcVal<real)tap(2,50);}tap(4,50);assert(tcStep==1&&!tcAsk);ru(7000);tap(4,50);assert(tcAsk);ru(12000);{int real=lround(1.1*(tcCalc(tcAvg)-25)+25);while(tcVal<real)tap(2,50);}tap(4,50);assert(tcStep==2);ru(300);shot();tap(4,1200);assert(mode==M_TVIEW&&tcalOwn&&!heating);shot();fprintf(stderr,"по двум точкам: 425 -> %.0f, надо 465\n",tcCalc(6600));assert(fabs(tcCalc(6600)-465)<12);T("калибровка по двум точкам");
 tcalSave(nullptr);PIN[16]=0;ru(300);
 // тест ПИД на разных ПИД
 for(int v=0;v<3;v++){parDef();if(v==1){par[P_KP]=250;par[P_KI]=600;par[P_KD]=0;}if(v==2)pl.K=1000;ru(1000);waitBlow(600);tmenuStart(2);ru(50);tap(4,50);assert(mode==M_PTEST);PIN[16]=0;ru(1000);if(!v)shot();PIN[16]=1;t=0;while(ptPh<5&&t<400){ru(1000);t++;if(t==20&&!v)shot();}assert(ptPh==5&&!heating&&!DW[5]);fprintf(stderr,"тест %d: %d с, разгон %.1f, +%.1f, %.1f..%.1f, смен %d, мощн %.0f (%.0f-%.0f), шум %.2f, вент %.1f, K %.1f T %.1f L %.1f\n",v,t,ptRise,ptOver,ptMin,ptMax,ptCross,ptPwSum/ptNum,ptPwMin,ptPwMax,sqrt(ptNoise/ptNum),ptFan,ptK,ptTau,ptLag);assert(ptStepOk);if(v<2)for(int i=0;i<4;i++){shot();tap(0,50);}PIN[16]=0;ru(300);tap(4,50);assert(mode==M_TMENU&&openDuty<0);}
 tap(4,50);PIN[16]=1;ru(150000);assert(ptPh>=3&&openDuty>=0);PIN[16]=0;ru(200);assert(mode==M_TMENU&&openDuty<0&&!heating&&!DW[5]);pl.K=750;T("тест ПИД, прерывание стойкой");
 // нагреватель, похожий на измеренный: K 13,9 T 12,5 L 2,4
 pl.K=1067;pl.tau=9.6;pl.lag=1.4;pl.dead=1.0;parDef();
 for(int T=100;T<=450;T+=50){mode=M_MAIN;err=0;on=true;waitStand=false;temp=T;fan=5;PIN[16]=0;ru(500);waitBlow(900);ru(20000);PIN[16]=1;double mx=0;int rr=0;READY=0;for(int i=0;i<60000;i++){ru(1);if(pl.Tc>mx)mx=pl.Tc;if(!rr&&pl.Tc>T-5)rr=i;}double a=999,b=0;for(int i=0;i<30000;i++){ru(1);if(pl.Tc<a)a=pl.Tc;if(pl.Tc>b)b=pl.Tc;}fprintf(stderr,"цель %d: разгон %.0f с, перебег %.0f, держит %.1f..%.1f, err %d сигнал %d\n",T,rr/1000.-2,mx-T,a-T,b-T,err,READY);assert(!err&&READY==3);}
 PIN[16]=0;
 fclose(o);fprintf(stderr,"ВСЁ, экранов %d\n",shots);}
