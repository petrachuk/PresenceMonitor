#include "Arduino.h"
#include "EEPROM.h"
int g_pin[32]; int g_pinMode[32]; void (*g_pinHook)(uint8_t,int,int)=nullptr; std::string g_log; int g_toneOn; unsigned g_toneStarts; SerialStub Serial;
unsigned char g_eeprom[1024]; unsigned g_eepromWrites; EEPROMStub EEPROM;
#include "Config.h"
#include "Beeper.h"
#include "Button.h"
#include "Presence.h"
#include "Reminders.h"
#include "Storage.h"
#include "Rtc.h"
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
  uint32_t now; uint32_t lastAwayMs=0; int enters=0, leaves=0; std::vector<std::pair<uint32_t,int>> reminds;
  explicit Sim(uint32_t start=0):now(start){}
  // one tick
  void tick(int16_t dist,bool pirHigh){
    now+=SENSOR_TICK_MS; g_pin[PIR_PIN]=pirHigh;
    for(uint32_t t=now-SENSOR_TICK_MS+1;t<=now;t+=10){ beeper.update(t); RemindType before=rem.active(); rem.update(t); (void)before; }
    pir.update(now);
    PresenceEvent e=det.update(dist,pir,now);
    if(e==PresenceEvent::ENTERED){enters++; lastAwayMs=clock.personReturned(); rem.personReturned(lastAwayMs,now);}
    if(e==PresenceEvent::LEFT){leaves++; uint32_t ago=det.msSinceSeen(now); clock.personLeft(ago); rem.personLeft(ago,now);}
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
    // the empty scene was at 700 mm before, so the calm exit at 520 mm needs the long confirmation
    s.run(180000,520,1.0,false); CHECK(s.leaves==0);
    s.run(240000,520,1.0,false); CHECK(s.leaves==1); CHECK(s.enters==1); // no re-entry flap
    CHECK(g_log.find("LEAVE,calm")!=std::string::npos);
    s.run(600000,520,1.0,false); CHECK(s.enters==1);
    // total sit time ~ 5 s + 30 min. The exit delay (30...65 s) is not counted.
    double min=s.clock.totalMs()/60000.0; printf("   total=%.2f min\n",min); CHECK(min>30.0 && min<30.35);
  }
  { // leaves, chair 40 cm farther with noisy echo -> "far"
    g_log.clear(); Sim s(start); s.run(20000,900,1.0,false);
    s.run(5000,500,30,true); CHECK(s.enters==1);
    s.run(600000,500,8,false,20000);
    s.run(120000,950,6,false); printf("   far log: %s leaves=%d sd=%.1f mean=%.0f base=%.0f pir=%u\n",g_log.c_str(),s.leaves,s.det.stddevMm(),s.det.meanMm(),s.det.farLimitMm(),s.pir.idleTicks()); CHECK(s.leaves==1); CHECK(g_log.find("LEAVE,far")!=std::string::npos);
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

static const uint32_t LONG_AWAY=3600000u;
void testReminderPhases(){
  Beeper b; ReminderManager r(b); uint32_t now=0xFFFFF000u; // near millis wrap
  r.personReturned(LONG_AWAY,now);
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
  r.personReturned(LONG_AWAY,now); CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS);
  // the person leaves during a reminder: the reminder continues and ends with the DONE sound
  now+=LOOK_INTERVAL_MS; r.check(true,0,now); CHECK(r.active()==RemindType::LOOK20);
  r.personLeft(1000,now+5000); r.check(false,0,now+5250); CHECK(r.active()==RemindType::LOOK20);
  g_toneOn=0; now+=27000; r.update(now); CHECK(r.active()==RemindType::NONE); CHECK(g_toneOn==1);
  CHECK(r.breaksOffered()==3); CHECK(r.breaksTaken()==2);
  // a postponed periodic reminder: the person makes the break without the device -> done and counted
  r.personReturned(LONG_AWAY,now); now+=LOOK_INTERVAL_MS; r.check(true,0,now); CHECK(r.active()==RemindType::LOOK20); r.postpone(now);
  r.personReturned(LOOK_DURATION_MS-1,now); CHECK(r.msToNext(0,now)==POSTPONE_MS); // too short: still postponed
  r.personReturned(LOOK_DURATION_MS,now); CHECK(r.msToNext(0,now)>POSTPONE_MS); CHECK(r.breaksOffered()==4); CHECK(r.breaksTaken()==3);
  // a postponed day reminder stays after an absence
  r.check(true,LIMIT_TOTAL_MS,now); CHECK(r.active()==RemindType::LIMIT); r.postpone(now); r.personReturned(LONG_AWAY,now);
  r.check(true,LIMIT_TOTAL_MS,now+POSTPONE_MS-1); CHECK(r.active()==RemindType::NONE);
  r.check(true,LIMIT_TOTAL_MS,now+POSTPONE_MS); CHECK(r.active()==RemindType::LIMIT);
  // second toggle switches quiet mode off; new day clears the counters
  r.cancel(); r.toggleQuiet(now); r.toggleQuiet(now); CHECK(r.quietMsLeft(now)==0);
  r.resetDaily(); CHECK(r.breaksOffered()==0); CHECK(r.breaksTaken()==0);
  // restoreDaily
  ReminderManager q(b); q.personReturned(LONG_AWAY,0); q.restoreDaily(LONG1_TOTAL_MS+5); q.check(true,LONG1_TOTAL_MS+5,1000); CHECK(q.active()==RemindType::NONE);
}

// Absence is a break; intervals count the sitting time only.
void testAbsenceRules(){
  Beeper b; ReminderManager r(b); uint32_t now=0xFFFFE000u;
  r.personReturned(LONG_AWAY,now); CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS);
  // 10 min of sitting, then 15 s away: nothing starts again, the 15 s are not counted
  now+=10*MINUTE_MS; now+=15000; r.personReturned(15000,now);
  CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS-10*MINUTE_MS);
  // 1 min away: LOOK20 starts again, MICRO does not (sitting time for MICRO is still 10 min)
  now+=MINUTE_MS; r.personReturned(MINUTE_MS,now); CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS);
  now+=LOOK_INTERVAL_MS; r.check(true,0,now); CHECK(r.active()==RemindType::LOOK20); r.skip(now);
  // skip started LOOK20 again; MICRO: 45 - 30 = 15 min left -> merge rule hides LOOK20 (20 min)
  CHECK(r.msToNext(0,now)==MICRO_INTERVAL_MS-30*MINUTE_MS);
  // 3 min away: MICRO and LOOK20 start again, ACTIVE does not
  now+=3*MINUTE_MS; r.personReturned(3*MINUTE_MS,now); CHECK(r.msToNext(0,now)==LOOK_INTERVAL_MS);
  now+=MICRO_INTERVAL_MS; // sitting 30+45 = 75 min for ACTIVE: 15 min left; MICRO is due now
  r.check(true,0,now); CHECK(r.active()==RemindType::MICRO); r.skip(now);
  // 6 min away: all intervals start again
  now+=6*MINUTE_MS; r.personReturned(6*MINUTE_MS,now);
  now+=ACTIVE_INTERVAL_MS-1; r.check(true,0,now); CHECK(r.active()==RemindType::NONE);
  now+=1; r.check(true,0,now); CHECK(r.active()==RemindType::ACTIVE);
  // ACTIVE break: the person stays at the desk -> not counted
  uint8_t taken=r.breaksTaken(); uint32_t st=now;
  for(uint32_t t=st;t<st+7000+ACTIVE_DURATION_MS;t+=SENSOR_TICK_MS){ r.check(true,0,t); r.update(t); }
  r.update(st+7000+ACTIVE_DURATION_MS); CHECK(r.active()==RemindType::NONE); CHECK(r.breaksTaken()==taken);
  // ACTIVE break: the person is away for 3 of 5 minutes -> counted
  now=st+7000+ACTIVE_DURATION_MS+ACTIVE_INTERVAL_MS; r.check(true,0,now); CHECK(r.active()==RemindType::ACTIVE); st=now;
  for(uint32_t t=st;t<st+7000+ACTIVE_DURATION_MS;t+=SENSOR_TICK_MS){ bool away=(t-st)>=60000 && (t-st)<240000;
    if((t-st)==60000) r.personLeft(45000,t); r.check(!away,0,t); r.update(t); }
  r.update(st+7000+ACTIVE_DURATION_MS); CHECK(r.active()==RemindType::NONE); CHECK(r.breaksTaken()==taken+1);
}

// Sit clock: late exit report, short and long absences.
void testSessions(uint32_t start){
  printf("-- sessions, start=%u\n",start);
  Sim s(start); s.run(20000,1450,1.0,false);
  s.run(5000,550,30,true); CHECK(s.enters==1);
  s.run(10*60000,550,8,false,20000);
  // 90 s away: the detector reports it late, the session continues
  s.run(90000,1450,1.5,false); CHECK(s.leaves==1);
  s.run(5000,550,30,true); CHECK(s.enters==2);
  printf("   away=%.0f s session=%.2f min\n",s.lastAwayMs/1000.0,s.clock.sessionMs()/60000.0);
  CHECK(s.lastAwayMs>80000 && s.lastAwayMs<100000);
  CHECK(s.clock.sessionMs()>10*60000 && s.clock.sessionMs()<10*60000+25000);
  CHECK(s.clock.totalMs()==s.clock.sessionMs());
  // 5 min away: a new session; the total continues
  s.run(10*60000,550,8,false,20000); uint32_t total=s.clock.totalMs();
  s.run(5*60000,1450,1.5,false); CHECK(s.leaves==2);
  s.run(5000,550,30,true); CHECK(s.enters==3);
  CHECK(s.clock.sessionMs()<10000); CHECK(s.clock.totalMs()>total-30000 && s.clock.totalMs()<total+30000);
  CHECK(g_log.find("LEAVE,far,")!=std::string::npos);
}

// Automatic far limit.
void testRange(uint32_t start){
  printf("-- range, start=%u\n",start);
  { RangeCalibrator c; CHECK(c.farLimitMm()==ENTRY_MAX_DISTANCE_MM);
    c.learnSeated(400); CHECK(c.farLimitMm()==ENTRY_MAX_DISTANCE_MM); c.learnSeated(780); c.learnSeated(780); CHECK(c.farLimitMm()>ENTRY_MAX_DISTANCE_MM); c=RangeCalibrator(); c.learnSeated(400);
    c.learnSeated(600); CHECK(c.seatedFarMm()==500); c.learnSeated(300); CHECK(c.seatedFarMm()>499);
    c.learnEmpty(1500); CHECK(c.isEmptyKnown()); CHECK(c.farLimitMm()==ENTRY_MAX_DISTANCE_MM); // empty scene is far: not below the default
    c.learnEmpty(1600); CHECK(c.emptyNearMm()==1500);
    for(int i=0;i<5000;i++) c.learnEmpty(650); CHECK(c.emptyNearMm()<651);
    CHECK(std::fabs(c.farLimitMm()-(c.seatedFarMm()+c.emptyNearMm())/2)<0.01);
    for(int i=0;i<5000;i++) c.learnEmpty(300); CHECK(!c.isEmptyKnown()); CHECK(c.farLimitMm()==ENTRY_MAX_DISTANCE_MM); } // wrong value: not used
  { // person sits near (350 mm); the empty chair is in the entry range (700 mm) with noise
    g_log.clear(); Sim s(start); s.run(120000,700,5,false); CHECK(s.enters==0);
    s.run(5000,350,30,true); CHECK(s.enters==1);
    s.run(20*60000,350,8,false,20000); CHECK(s.leaves==0);
    printf("   seated=%.0f empty=%.0f limit=%.0f\n",s.det.range().seatedFarMm(),s.det.range().emptyNearMm(),s.det.farLimitMm());
    CHECK(s.det.farLimitMm()>420 && s.det.farLimitMm()<560);
    s.run(120000,700,5,false); CHECK(s.leaves==1); CHECK(g_log.find("LEAVE,far")!=std::string::npos); }
  { // a new posture (350 -> 480 mm) with PIR motion: the limit follows, no exit
    Sim s(start); s.run(5000,350,30,true); s.run(10*60000,350,8,false,20000);
    s.run(10*60000,480,8,false,20000); CHECK(s.leaves==0); CHECK(s.det.range().seatedFarMm()>450);
    // the exit to an empty scene is not learned as a sitting distance
    float seated=s.det.range().seatedFarMm(); s.run(5000,700,150,true); s.run(180000,1450,1.5,false); CHECK(s.leaves==1);
    CHECK(std::fabs(s.det.range().seatedFarMm()-seated)<1.0f); }
}

// A person who does not move is not an empty chair, if the empty scene is known to be far.
void testStillPerson(uint32_t start){
  printf("-- still person, start=%u\n",start);
  Sim s(start); s.run(180000,1450,1.5,false);
  s.run(5000,560,30,true); CHECK(s.enters==1);
  s.run(5*60000,560,8,false,20000); CHECK(s.det.range().isEmptyKnown());
  printf("   seated=%.0f empty=%.0f limit=%.0f\n",s.det.range().seatedFarMm(),s.det.range().emptyNearMm(),s.det.farLimitMm());
  CHECK(s.det.farLimitMm()==ENTRY_MAX_DISTANCE_MM);
  s.run(4*60000,565,1.5,false); CHECK(s.leaves==0);      // 4 min without motion: stays
  s.run(60000,565,30,true); s.run(3*60000,1450,1.5,false); CHECK(s.leaves==1); // goes away: "far" works as before
  CHECK(g_log.find("LEAVE,far")!=std::string::npos);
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

void testSitClockWithRtc(){
  // the clock starts the day: a long absence must not reset the total
  SitClock c; uint32_t t=1000; c.update(false,t); c.setAbsenceResetEnabled(false);
  for(int i=0;i<4*600;i++){ t+=250; c.update(true,t);} CHECK(c.totalMs()==600000u);
  int resets=0; for(uint32_t i=0;i<4u*3600u*8u;i++){ t+=250; if(c.update(false,t)) resets++; }
  CHECK(resets==0); CHECK(c.totalMs()==600000u);
  c.setAbsenceResetEnabled(true); for(uint32_t i=0;i<4u*3600u*6u;i++){ t+=250; if(c.update(false,t)) resets++; } CHECK(resets==1);
}

static DayData dayData(uint32_t total,uint16_t stamp=0,uint8_t offered=0,uint8_t taken=0){ DayData d; d.totalSitMs=total; d.dayStamp=stamp; d.breaksOffered=offered; d.breaksTaken=taken; return d; }

void testStorage(){
  memset(g_eeprom,0xFF,sizeof g_eeprom); g_eepromWrites=0;
  { Storage s; DayData v=dayData(7); CHECK(!s.load(v)); s.save(dayData(0)); CHECK(g_eepromWrites==0);
    for(uint32_t i=1;i<=20;i++) s.save(dayData(i*1000)); CHECK(g_eepromWrites==20); s.save(dayData(20000)); CHECK(g_eepromWrites==20); }
  { Storage s; DayData v; CHECK(s.load(v)); CHECK(v.totalSitMs==20000); s.save(dayData(21000,9856,7,5)); }
  { Storage s; DayData v; CHECK(s.load(v)); CHECK(v==dayData(21000,9856,7,5));
    // a change of any field is saved
    s.save(dayData(21000,9856,7,6)); CHECK(g_eepromWrites==22); s.save(dayData(21000,9857,7,6)); CHECK(g_eepromWrites==23); }
  // corrupt the two newest records -> the record before them is used
  { int hits=0; for(int a=0;a<1024;a++){ uint32_t x; memcpy(&x,g_eeprom+a,4); if(x==21000){ if(++hits>1) g_eeprom[a]^=1; } }
    CHECK(hits==3); Storage s; DayData v; CHECK(s.load(v)); CHECK(v==dayData(21000,9856,7,5)); }
}

// Model of the DS1302 chip (data sheet rules): the chip reads a bit on the
// rising edge of CLK and gives the next bit on the falling edge, LSB first.
// A burst write is stored only if all 8 clock registers are written.
struct Ds1302Model{
  uint8_t reg[8]={0x80,0,0,1,1,1,0,0x80}; // clock halted, write-protected
  bool ce=false,haveCmd=false,reading=false; uint8_t cmd=0,shift=0,burst[8]; int bitCount=0,byteIndex=0,outBit=0,errors=0;
  void store(uint8_t index,uint8_t value){ if(index>7) return; if(index==7||!(reg[7]&0x80)) reg[index]=value; }
  void onPin(uint8_t pin,int level,int old){
    if(pin==RTC_CE_PIN){
      if(level&&!old){ if(g_pin[RTC_CLK_PIN]) errors++; ce=true; haveCmd=reading=false; bitCount=byteIndex=outBit=0; shift=0; }
      if(!level&&old){ if(haveCmd&&!reading&&((cmd>>1)&0x1F)==31&&byteIndex==8) for(int i=0;i<8;i++) store((uint8_t)i,burst[i]); ce=false; }
      return; }
    if(pin!=RTC_CLK_PIN||!ce||level==old) return;
    const uint8_t address=(uint8_t)((cmd>>1)&0x1F);
    if(level){ // rising edge
      if(reading) return;
      if(g_pinMode[RTC_DAT_PIN]!=OUTPUT) errors++;
      shift|=(uint8_t)((g_pin[RTC_DAT_PIN]?1:0)<<bitCount);
      if(++bitCount<8) return;
      if(!haveCmd){ cmd=shift; haveCmd=true; if(!(cmd&0x80)) errors++; reading=(cmd&1)!=0; }
      else { if(address==31){ if(byteIndex<8) burst[byteIndex]=shift; } else store(address,shift); byteIndex++; }
      shift=0; bitCount=0;
    } else if(reading){ // falling edge
      if(g_pinMode[RTC_DAT_PIN]!=INPUT) errors++; // the driver must release the line
      const int index=(address==31)?outBit/8:address; const uint8_t value=(index<8)?reg[index]:0;
      g_pin[RTC_DAT_PIN]=(value>>(outBit%8))&1; outBit++;
    }
  }
};
static Ds1302Model* g_rtcModel=nullptr;
static void rtcPinHook(uint8_t pin,int level,int old){ g_rtcModel->onPin(pin,level,old); }

void testRtc(){
  // day number: the day starts at DAY_START_HOUR
  auto stamp=[](uint16_t y,uint8_t mo,uint8_t d,uint8_t h,uint8_t mi){ DateTime t{y,mo,d,h,mi,0}; return dayStampOf(t); };
  CHECK(stamp(2000,1,1,0,0)==1); CHECK(stamp(2000,1,1,DAY_START_HOUR,0)==2);
  CHECK(stamp(2026,12,25,DAY_START_HOUR-1,59)+1==stamp(2026,12,25,DAY_START_HOUR,0));
  CHECK(stamp(2026,12,25,23,59)==stamp(2026,12,26,DAY_START_HOUR-1,59));
  CHECK(stamp(2026,12,31,12,0)+1==stamp(2027,1,1,12,0));
  CHECK(stamp(2028,2,28,12,0)+2==stamp(2028,3,1,12,0)); CHECK(stamp(2027,2,28,12,0)+1==stamp(2027,3,1,12,0));
  CHECK(stamp(2099,12,31,23,0)>stamp(2099,12,31,0,0)); CHECK(stamp(2026,12,25,12,0)==9857);
  // text to time
  DateTime t{};
  CHECK(parseDateTime("2026-12-25 14:30:05",t)); CHECK(t.year==2026&&t.month==12&&t.day==25&&t.hour==14&&t.minute==30&&t.second==5);
  CHECK(parseDateTime(" 20280229235959",t)); CHECK(t.day==29);
  CHECK(!parseDateTime("2026-13-01 00:00:00",t)); CHECK(!parseDateTime("2027-02-29 00:00:00",t));
  CHECK(!parseDateTime("2026-12-25 24:00:00",t)); CHECK(!parseDateTime("2026-12-25 14:30",t));
  CHECK(!parseDateTime("2026-12-25 14:30:050",t)); CHECK(!parseDateTime("",t)); CHECK(!parseDateTime("1999-12-25 14:30:05",t));

  // driver with the chip model
  Ds1302Model chip; g_rtcModel=&chip; g_pinHook=rtcPinHook;
  Ds1302 rtc; rtc.begin();
  CHECK(!rtc.read(t)); // clock halted: time is not set
  DateTime set{2026,12,25,14,30,5}; rtc.write(set);
  const uint8_t expected[8]={0x05,0x30,0x14,0x25,0x12,0x01,0x26,0x00};
  CHECK(memcmp(chip.reg,expected,8)==0);
  DateTime got{}; CHECK(rtc.read(got)); CHECK(got.year==2026&&got.month==12&&got.day==25&&got.hour==14&&got.minute==30&&got.second==5);
  DateTime last{2099,12,31,23,59,59}; rtc.write(last); CHECK(rtc.read(got)); CHECK(got.year==2099&&got.hour==23&&got.second==59);
  // 12-hour mode in the chip
  chip.reg[2]=0x80|0x20|0x02; CHECK(rtc.read(got)); CHECK(got.hour==14);
  chip.reg[2]=0x80|0x12; CHECK(rtc.read(got)); CHECK(got.hour==0);
  chip.reg[2]=0x80|0x20|0x12; CHECK(rtc.read(got)); CHECK(got.hour==12);
  // wrong data in the chip
  chip.reg[2]=0x14; chip.reg[4]=0x13; CHECK(!rtc.read(got)); chip.reg[4]=0x12;
  chip.reg[0]|=0x80; CHECK(!rtc.read(got));
  CHECK(chip.errors==0);
  // no module: the data line stays HIGH or LOW
  g_pinHook=nullptr; g_rtcModel=nullptr;
  g_pin[RTC_DAT_PIN]=1; CHECK(!rtc.read(got)); g_pin[RTC_DAT_PIN]=0; CHECK(!rtc.read(got));
}

int main(){
  testStats(); testPresence(0); testPresence(0xFFFF0000u); testReminders(0); testReminders(0xFFF00000u);
  testReminderPhases(); testAbsenceRules(); testSessions(0); testSessions(0xFFFF0000u); testRange(0); testRange(0xFFFF0000u); testStillPerson(0); testStillPerson(0xFFFF0000u); testBeeper(); testButton(); testSitClock(); testSitClockWithRtc(); testStorage(); testRtc();
  printf(fails?"FAILED: %d\n":"ALL OK\n",fails); return fails;
}
