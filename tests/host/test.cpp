#include "Arduino.h"
#include "EEPROM.h"
int g_pin[32]; std::string g_log; int g_toneOn; unsigned g_toneStarts; SerialStub Serial;
unsigned char g_eeprom[1024]; unsigned g_eepromWrites; EEPROMStub EEPROM;
#include "Config.h"
#include "Beeper.h"
#include "Button.h"
#include "Presence.h"
#include "Reminders.h"
#include "Storage.h"
#include <vector>
#include <random>
static int fails=0;
#define CHECK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); fails++; } }while(0)

static std::mt19937 rng(1);
static int16_t noisy(double mean,double sd){ std::normal_distribution<double> d(mean,sd); return (int16_t)std::lround(d(rng)); }

void testStats(){
  DistanceWindow w; std::vector<int> v;
  for(int i=0;i<200;i++){ int16_t x=noisy(3900,40); w.add(x); v.push_back(x);
    int n=(int)std::min<size_t>(v.size(),WINDOW_SIZE); double s=0,q=0;
    for(int k=0;k<n;k++) s+=v[v.size()-1-k]; double m=s/n;
    for(int k=0;k<n;k++){ double d=v[v.size()-1-k]-m; q+=d*d; }
    double sd=std::sqrt(q/n);
    CHECK(std::fabs(w.meanMm()-m)<0.01); CHECK(std::fabs(w.stddevMm()-sd)<0.01);
  }
  DistanceWindow c; for(int i=0;i<30;i++) c.add(523); CHECK(c.stddevMm()==0.0f); CHECK(c.meanMm()==523.0f);
}

struct Sim{
  PirSensor pir; PresenceDetector det; SitClock clock; Beeper beeper; ReminderManager rem{beeper};
  uint32_t now; int enters=0, leaves=0; std::vector<std::pair<uint32_t,int>> reminds;
  explicit Sim(uint32_t start=0):now(start){}
  // one tick
  void tick(int16_t dist,bool pirHigh){
    now+=SENSOR_TICK_MS; g_pin[PIR_PIN]=pirHigh;
    for(uint32_t t=now-SENSOR_TICK_MS+1;t<=now;t+=10){ beeper.update(t); RemindType before=rem.active(); rem.update(t); (void)before; }
    pir.update(now);
    PresenceEvent e=det.update(dist,pir,now);
    if(e==PresenceEvent::ENTERED){enters++; clock.startSession(); rem.restartSession(now);} 
    if(e==PresenceEvent::LEFT){leaves++; rem.personLeft();}
    if(clock.update(det.isPresent(),now)) rem.resetDaily();
    RemindType b=rem.active();
    rem.check(det.isPresent(),clock.totalMs(),now);
    if(b==RemindType::NONE && rem.active()!=RemindType::NONE) reminds.push_back({now,(int)rem.active()});
  }
  void run(uint32_t ms,double mean,double sd,bool pirHigh,int pirEveryMs=0){
    uint32_t end=now+ms; while((int32_t)(end-now)>0){ bool p=pirHigh; if(pirEveryMs) p=((now/SENSOR_TICK_MS)%(pirEveryMs/SENSOR_TICK_MS))<8; tick(mean<0?(int16_t)-1:noisy(mean,sd),p);} }
};

void testPresence(uint32_t start){
  printf("-- presence, start=%u\n",start);
  { // boot, empty desk (chair at 70 cm, still), no PIR: must not enter
    Sim s(start); s.run(120000,700,1.0,false); CHECK(s.enters==0); }
  { // PIR high during warm-up only: must not enter
    Sim s(0); s.run(10000,700,1.0,true); CHECK(s.enters==0); }
  { // person arrives (motion+PIR), works with PIR every 20 s, then leaves; chair same distance
    Sim s(start); s.run(60000,700,1.0,false);
    s.run(5000,500,30,true); CHECK(s.enters==1); CHECK(s.det.isPresent());
    s.run(30*60000,500,8,false,20000); CHECK(s.leaves==0);
    s.run(180000,520,1.0,false); CHECK(s.leaves==1); CHECK(s.enters==1); // no re-entry flap
    CHECK(g_log.find("LEAVE,calm")!=std::string::npos);
    s.run(600000,520,1.0,false); CHECK(s.enters==1);
    // total sit time ~ 5 s + 30 min + exit delay (<= ~65 s)
    double min=s.clock.totalMs()/60000.0; printf("   total=%.2f min\n",min); CHECK(min>30.0 && min<31.5);
  }
  { // leaves, chair 40 cm farther with noisy echo -> "far"
    g_log.clear(); Sim s(start); s.run(20000,900,1.0,false);
    s.run(5000,500,30,true); CHECK(s.enters==1);
    s.run(600000,500,8,false,20000);
    s.run(120000,950,6,false); printf("   far log: %s leaves=%d sd=%.1f mean=%.0f base=%.0f pir=%u\n",g_log.c_str(),s.leaves,s.det.stddevMm(),s.det.meanMm(),s.det.seatedMeanMm(),s.pir.idleTicks()); CHECK(s.leaves==1); CHECK(g_log.find("LEAVE,far")!=std::string::npos);
    s.run(600000,950,6,false); CHECK(s.enters==1);
  }
  { // leaves, scene at 85 cm (above range), delta < 300, noise above calm threshold -> "far"
    g_log.clear(); Sim s(start); s.run(20000,850,4,false);
    s.run(5000,600,30,true); CHECK(s.enters==1);
    s.run(600000,600,8,false,20000); CHECK(s.leaves==0);
    s.run(120000,850,4.5,false); CHECK(s.leaves==1); CHECK(g_log.find("LEAVE,far")!=std::string::npos);
    s.run(600000,850,4.5,false); CHECK(s.enters==1);
  }
  { // leaves, open room: no echo -> "miss", and no flapping afterwards
    g_log.clear(); Sim s(start); s.run(20000,-1,0,false); CHECK(s.enters==0);
    s.run(1000,500,30,true); s.run(5000,500,30,true); CHECK(s.enters==1);
    s.run(300000,500,30,false,20000);
    s.run(600000,-1,0,false); CHECK(s.leaves==1); CHECK(s.enters==1); CHECK(g_log.find("LEAVE,miss")!=std::string::npos);
    // PIR motion with no echo must not enter
    s.run(20000,-1,0,true); CHECK(s.enters==1);
  }
  { // still person for 20 s only (PIR idle < 30 s between motions): stays
    Sim s(start); s.run(5000,500,30,true); CHECK(s.enters==1);
    s.run(3600000,500,1.0,false,25000); CHECK(s.leaves==0); }
}

void testReminders(uint32_t start){
  printf("-- reminders, start=%u\n",start);
  Sim s(start); s.run(5000,500,30,true); CHECK(s.enters==1);
  uint32_t t0=s.now;
  // every minute: remember the predicted time of the next reminder
  std::vector<std::pair<uint32_t,uint32_t>> predictions; // (sample time, predicted start)
  for(int minute=0;minute<9*60;minute++){ s.run(60000,500,30,false,20000);
    if(s.rem.active()==RemindType::NONE){ uint32_t d=s.rem.msToNext(s.clock.totalMs(),s.now);
      if(d!=ReminderManager::NO_REMINDER) predictions.push_back({s.now,s.now+d}); } }
  { int checked=0; double worst=0;
    for(auto&p:predictions){ for(auto&r:s.reminds){ if((int32_t)(r.first-p.first)>0){ double err=std::fabs((double)(int32_t)(r.first-p.second))/1000.0; if(err>worst) worst=err; CHECK(err<=1.0); checked++; break; } } }
    printf("   msToNext: %d predictions checked, worst error %.2f s\n",checked,worst); CHECK(checked>300); }
  CHECK(s.leaves==0);
  for(auto&r:s.reminds) printf("   %6.1f min: type %d\n",(r.first-t0)/60000.0,r.second);
  // no two reminders closer than 15 min, except milestones
  for(size_t i=1;i<s.reminds.size();i++){ double gap=(s.reminds[i].first-s.reminds[i-1].first)/60000.0; CHECK(gap>=14.5); }
  int cnt[7]={0}; for(auto&r:s.reminds) cnt[r.second]++;
  CHECK(cnt[4]==1); CHECK(cnt[5]==1); CHECK(cnt[6]==1); CHECK(cnt[3]>=3);
}

void testReminderPhases(){
  Beeper b; ReminderManager r(b); uint32_t now=0xFFFFF000u; // near millis wrap
  r.restartSession(now);
  now+=LOOK_INTERVAL_MS; r.check(true,0,now); CHECK(r.active()==RemindType::LOOK20);
  uint32_t st=now;
  CHECK(r.phase(st+100)==RemindPhase::SHOW_TYPE);
  CHECK(r.phase(st+2000)==RemindPhase::PREPARE); CHECK(r.phaseSecondsLeft(st+2000)==5);
  CHECK(r.phaseSecondsLeft(st+6999)==1);
  CHECK(r.phase(st+7000)==RemindPhase::RUN); CHECK(r.phaseSecondsLeft(st+7000)==20);
  CHECK(r.phaseSecondsLeft(st+26999)==1);
  r.update(st+26999); CHECK(r.active()==RemindType::LOOK20);
  g_toneOn=0; r.update(st+27000); CHECK(r.active()==RemindType::NONE); CHECK(g_toneOn==1);
  // quiet mode blocks reminders and ends after QUIET_MS (or by the second toggle)
  now=st+27000; CHECK(r.breaksOffered()==1); CHECK(r.breaksTaken()==1);
  r.toggleQuiet(now); CHECK(r.quietMsLeft(now)==QUIET_MS);
  now+=MICRO_INTERVAL_MS; r.update(now-MICRO_INTERVAL_MS+QUIET_MS-1); CHECK(r.quietMsLeft(now-MICRO_INTERVAL_MS+QUIET_MS-1)==1);
  r.check(true,0,now-MICRO_INTERVAL_MS+QUIET_MS-1); CHECK(r.active()==RemindType::NONE);
  r.update(now); CHECK(r.quietMsLeft(now)==0); CHECK(g_log.find("QUIET_OFF")!=std::string::npos);
  r.check(true,0,now); CHECK(r.active()==RemindType::MICRO); CHECK(r.breaksOffered()==2);
  // postpone: the same reminder starts again after POSTPONE_MS and is counted once
  r.postpone(now); CHECK(r.active()==RemindType::NONE); CHECK(r.msToNext(0,now)==POSTPONE_MS);
  r.check(true,0,now+POSTPONE_MS-1); CHECK(r.active()==RemindType::NONE);
  now+=POSTPONE_MS; r.check(true,0,now); CHECK(r.active()==RemindType::MICRO); CHECK(r.breaksOffered()==2);
  // skip: not counted as taken, intervals start again
  r.skip(now); CHECK(r.active()==RemindType::NONE); CHECK(r.breaksTaken()==1); CHECK(r.msToNext(0,now)<=LOOK_INTERVAL_MS);
  r.restartSession(now); CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS);
  // the person leaves during a reminder: the break is counted
  now+=LOOK_INTERVAL_MS; r.check(true,0,now); CHECK(r.active()==RemindType::LOOK20);
  r.personLeft(); CHECK(r.active()==RemindType::NONE); CHECK(r.breaksOffered()==3); CHECK(r.breaksTaken()==2);
  // a postponed periodic reminder is dropped after an absence, a postponed day reminder stays
  r.restartSession(now); now+=LOOK_INTERVAL_MS; r.check(true,0,now); r.postpone(now); r.restartSession(now);
  CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS);
  r.check(true,LIMIT_TOTAL_MS,now); CHECK(r.active()==RemindType::LIMIT); r.postpone(now); r.restartSession(now);
  r.check(true,LIMIT_TOTAL_MS,now+POSTPONE_MS-1); CHECK(r.active()==RemindType::NONE);
  r.check(true,LIMIT_TOTAL_MS,now+POSTPONE_MS); CHECK(r.active()==RemindType::LIMIT);
  // second toggle switches quiet mode off; new day clears the counters
  r.cancel(); r.toggleQuiet(now); r.toggleQuiet(now); CHECK(r.quietMsLeft(now)==0);
  r.resetDaily(); CHECK(r.breaksOffered()==0); CHECK(r.breaksTaken()==0);
  // restoreDaily
  ReminderManager q(b); q.restartSession(0); q.restoreDaily(LONG1_TOTAL_MS+5); q.check(true,LONG1_TOTAL_MS+5,1000); CHECK(q.active()==RemindType::NONE);
}

void testBeeper(){
  Beeper b; g_toneOn=0; uint32_t t=0xFFFFFF00u; b.play(Sound::MICRO,t); CHECK(g_toneOn==1);
  b.update(t+199); CHECK(g_toneOn==1); b.update(t+200); CHECK(g_toneOn==0);
  b.update(t+349); CHECK(g_toneOn==0); b.update(t+350); CHECK(g_toneOn==1);
  b.update(t+549); CHECK(g_toneOn==1); b.update(t+550); CHECK(g_toneOn==0);
  b.update(t+5000); CHECK(g_toneOn==0);
}

void testButton(){
  Button b; uint32_t t=0xFFFFFFF0u; g_pin[BUTTON_PIN]=HIGH; int s=0,l=0;
  auto run=[&](int level,uint32_t ms){ g_pin[BUTTON_PIN]=level; for(uint32_t i=0;i<ms;i++){ auto e=b.update(++t); if(e==Button::Event::SHORT_PRESS)s++; if(e==Button::Event::LONG_PRESS)l++; } };
  run(HIGH,100); run(LOW,200); CHECK(s==0); run(HIGH,100); CHECK(s==1&&l==0);
  run(LOW,10); run(HIGH,100); CHECK(s==1); // bounce shorter than debounce
  run(LOW,1549); CHECK(l==0); run(LOW,10); CHECK(l==1); run(LOW,3000); CHECK(l==1); run(HIGH,100); CHECK(s==1&&l==1);
}

void testSitClock(){
  SitClock c; uint32_t t=0xFFF00000u; c.update(false,t);
  for(int i=0;i<4*3600;i++){ t+=250; c.update(true,t);} CHECK(c.totalMs()==3600000u); CHECK(c.sessionMs()==3600000u);
  int resets=0; for(uint32_t i=0;i<4u*3600u*30u;i++){ t+=250; if(c.update(false,t)) {resets++; CHECK(i==4u*3600u*6u-1);} }
  CHECK(resets==1); CHECK(c.totalMs()==0);
}

void testStorage(){
  memset(g_eeprom,0xFF,sizeof g_eeprom); g_eepromWrites=0;
  { Storage s; uint32_t v=7; CHECK(!s.load(v)); s.save(0); CHECK(g_eepromWrites==0);
    for(uint32_t i=1;i<=20;i++) s.save(i*1000); CHECK(g_eepromWrites==20); s.save(20000); CHECK(g_eepromWrites==20); }
  { Storage s; uint32_t v=0; CHECK(s.load(v)); CHECK(v==20000); s.save(21000); }
  { Storage s; uint32_t v=0; CHECK(s.load(v)); CHECK(v==21000); }
  // corrupt the newest record -> previous one is used
  { for(int a=0;a<1024;a++){ uint32_t x; memcpy(&x,g_eeprom+a,4); if(x==21000){ g_eeprom[a]^=1; break; } }
    Storage s; uint32_t v=0; CHECK(s.load(v)); CHECK(v==20000); }
}

int main(){
  testStats(); testPresence(0); testPresence(0xFFFF0000u); testReminders(0); testReminders(0xFFF00000u);
  testReminderPhases(); testBeeper(); testButton(); testSitClock(); testStorage();
  printf(fails?"FAILED: %d\n":"ALL OK\n",fails); return fails;
}
