// Tests for app/firmwareplan.cpp (no Zune or Qt needed):
//   g++ -std=c++17 -Iapp tools/firmwareplan_test.cpp app/firmwareplan.cpp -o /tmp/fp && /tmp/fp
// License: GPL-3.0-or-later
#include "firmwareplan.h"
#include <cstdio>
using namespace fwplan;
static int fails=0;
#define CHECK(c,m) do{ if(c) printf("ok   %s\n",m); else {printf("FAIL %s\n",m); fails++;} }while(0)
static Pick P(int k,const char*v="3.30",int b=0){Pick p;p.kind=k;p.version=v;p.ebootBuild=b;return p;}
int main(){
  auto r=runningBoot("03.30.00039.00-00435"); CHECK(r.kind==Boot::Retail&&r.build==435,"3.30 retail 435");
  r=runningBoot("02.01.00004.00-00642"); CHECK(r.kind==Boot::Test&&r.build==642,"2.1b4 test 642");
  r=runningBoot("01.00.00193.00-02.04"); CHECK(r.kind==Boot::Ambiguous10,"1.0 ambiguous");
  r=runningBoot("00.00.00000.00-00.00"); CHECK(r.kind==Boot::Unknown,"recovery unknown");
  Input in; in.running=runningBoot("03.30.00039.00-00435"); in.battery=80;
  in.nk=P(Retail); auto x=evaluate(in); CHECK(x.ok()&&x.confirmations.empty()&&x.send.size()==1,"plain 3.30 nk restore: no questions");
  in.nk=P(Custom,""); x=evaluate(in); CHECK(!x.ok(),"custom nk on retail bootloader refused"); printf("     %s\n",x.refusals[0].c_str());
  in.nk=P(Test,"2.1b4-test"); x=evaluate(in); CHECK(!x.ok(),"test nk on retail refused");
  in.eboot=P(Test,"2.1b4-test",642); in.recovery=P(Test,"2.1b4-test"); x=evaluate(in);
  CHECK(x.ok()&&x.send.size()==3&&x.confirmations.size()==2,"test set with test eboot allowed with 2 confirmations");
  in.eboot=P(Retail,"3.30",435); in.nk=P(Retail); in.recovery=P(None); x=evaluate(in);
  CHECK(x.ok()&&x.send.size()==1&&!x.notes.empty(),"same eboot build skipped");
  Input t; t.running=runningBoot("02.01.00004.00-00642"); t.battery=80; t.nk=P(Custom,""); x=evaluate(t);
  CHECK(x.ok()&&x.confirmations.size()==1,"custom nk on TEST bootloader: allowed with confirmation");
  t.eboot=P(Retail,"3.30",435); t.nk=P(Retail); x=evaluate(t); CHECK(!x.ok(),"retail eboot w/o retail recovery on TEST refused");
  t.recovery=P(Retail); x=evaluate(t); CHECK(x.ok()&&x.confirmations.size()==2,"leaving TEST bootloader: confirmations");
  t.battery=40; x=evaluate(t); CHECK(!x.ok(),"eboot needs 50% battery");
  Input rec; rec.running=runningBoot("00.00.00000.00-00.00"); rec.recoveryMode=true; rec.nk=P(Retail); x=evaluate(rec);
  CHECK(x.ok()&&x.confirmations.empty(),"recovery mode, retail nk: fine");
  rec.nk=P(Custom,""); x=evaluate(rec); CHECK(x.ok()&&x.confirmations.size()==1,"recovery mode custom nk: confirm");
  Input e; e.running=runningBoot("03.30.00039.00-00435"); e.eboot=P(Custom,""); x=evaluate(e); CHECK(!x.ok(),"custom eboot refused");
  Input lo; lo.running=runningBoot("03.30.00039.00-00435"); lo.battery=20; lo.nk=P(Retail); x=evaluate(lo); CHECK(!x.ok(),"low battery refused");
  Builds sc; sc.retail={799,1003,1040,1613,1620}; sc.test={}; sc.ambiguous={};
  r=runningBoot("03.30.00039.00-01620",sc); CHECK(r.kind==Boot::Retail&&r.build==1620,"zune 4/8/16 3.30: retail 1620");
  r=runningBoot("00.00.00000.00-00000",sc); CHECK(r.kind==Boot::Unknown,"zune 4/8/16 recovery: unknown");
  r=runningBoot("03.30.00039.00-01620"); CHECK(r.kind==Boot::Unknown,"1620 isn't a Zune 30 build");
  Input s4; s4.running=runningBoot("03.30.00039.00-01620",sc); s4.battery=80; s4.nk=P(Retail); x=evaluate(s4);
  CHECK(x.ok()&&x.confirmations.empty(),"zune 4: plain 3.30 nk restore, no questions");
  s4.eboot=P(Retail,"3.30",1620); x=evaluate(s4); CHECK(x.ok()&&x.send.size()==1,"zune 4: same bootloader skipped");
  printf("%s\n",fails?"SOME FAILED":"all plan tests passed"); return fails;
}
