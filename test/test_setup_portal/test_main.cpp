#include <unity.h>
#include "NetworkLease.h"
#include "SetupPolicy.h"
#include "SetupEdit.h"

using namespace setupportal;

void testOnlyLocalRequestCanStartAfterDrain() {
  Session s;
  TEST_ASSERT_TRUE(s.next(1, true, false, false) == Step::Idle);
  TEST_ASSERT_FALSE(s.request(2, true, false));
  TEST_ASSERT_FALSE(s.request(3, false, true));
  TEST_ASSERT_TRUE(s.request(4, false, false));
  TEST_ASSERT_TRUE(s.next(5, false, false, false) == Step::Wait);
  TEST_ASSERT_TRUE(s.next(6, true, false, false) == Step::Start);
}

void testHardDeadlineIncludesWaitAndSurvivesWrap() {
  Session s;
  const uint32_t start = UINT32_MAX - 1000;
  s.request(start, false, false);
  TEST_ASSERT_EQUAL_UINT32(600, s.seconds(start));
  TEST_ASSERT_EQUAL_UINT32(599, s.seconds(start + 1000));
  TEST_ASSERT_TRUE(s.next(start + 10000, true, false, false) == Step::Start);
  s.state = Step::Serve;
  TEST_ASSERT_FALSE(s.request(start + 590000, false, false));
  TEST_ASSERT_EQUAL_UINT32(1, s.seconds(start + 599999));
  TEST_ASSERT_TRUE(s.next(start + 599999, false, false, false) == Step::Serve);
  TEST_ASSERT_TRUE(s.next(start + 600000, false, false, false) == Step::Close);
}

void testRepeatedExtensionAndBoundedTransferGrace() {
  Session s;const uint32_t start=UINT32_MAX-200;
  TEST_ASSERT_TRUE(s.request(start,false,false));TEST_ASSERT_FALSE(s.canExtend(start));
  s.next(start,true,false,false);s.state=Step::Serve;
  TEST_ASSERT_TRUE(s.canExtend(start+590000));TEST_ASSERT_TRUE(s.extend(start+590000));
  TEST_ASSERT_EQUAL_UINT32(610,s.seconds(start+590000));
  TEST_ASSERT_TRUE(s.extend(start+590000));TEST_ASSERT_EQUAL_UINT32(1210,s.seconds(start+590000));
  TEST_ASSERT_TRUE(s.extend(start+590000));TEST_ASSERT_EQUAL_UINT32(1810,s.seconds(start+590000));
  TEST_ASSERT_FALSE(s.extend(start+590000));TEST_ASSERT_FALSE(s.extend(start+600000));
  TEST_ASSERT_TRUE(s.extend(start+601000));TEST_ASSERT_EQUAL_UINT32(2399,s.seconds(start+601000));
  TEST_ASSERT_FALSE(s.extend(start+601000));
  // Repeated manual renewals can span millis wrap without overflow.
  uint32_t now=start+601000;
  for(int i=0;i<8000;++i){now+=600000;TEST_ASSERT_TRUE(s.extend(now));TEST_ASSERT_EQUAL_UINT32(2399,s.seconds(now));}
  TEST_ASSERT_FALSE(s.noteMediaProgress(now+2339000));
  TEST_ASSERT_TRUE(s.next(now+2399000,false,false,false,true)==Step::Serve);
  TEST_ASSERT_TRUE(s.finishingMedia(now+2399000,true));
  TEST_ASSERT_FALSE(s.extend(now+2399000));
  TEST_ASSERT_TRUE(s.next(now+2699000,false,false,false,true)==Step::Close);
  TEST_ASSERT_FALSE(s.extend(now+2699000));
  s.finish();s.request(start,false,false);s.state=Step::Serve;TEST_ASSERT_TRUE(s.extend(start+590000));
  TEST_ASSERT_TRUE(s.next(start+1200000,false,false,false,true)==Step::Serve);
  TEST_ASSERT_TRUE(s.finishingMedia(start+1200000,true));
  TEST_ASSERT_TRUE(s.next(start+1500000,false,false,false,true)==Step::Close);
  s.finish();s.request(start,false,false);s.state=Step::Serve;
  TEST_ASSERT_TRUE(s.next(start+600000,false,true,false,true)==Step::Close);
  s.finish();s.request(start,false,false);s.state=Step::Serve;
  TEST_ASSERT_TRUE(s.next(start+600000,false,false,true,true)==Step::Close);
  s.finish();s.request(start,false,false);s.state=Step::Serve;
  TEST_ASSERT_TRUE(s.next(start+600000,false,false,false,true)==Step::Serve);
  TEST_ASSERT_FALSE(s.extend(start+600001));
  TEST_ASSERT_TRUE(s.next(start+600002,false,false,false,false)==Step::Serve);
  TEST_ASSERT_TRUE(s.next(start+620001,false,false,false,false)==Step::Serve);
  TEST_ASSERT_TRUE(s.next(start+620002,false,false,false,false)==Step::Close);
}

void testAutomaticMediaProgressExtension(){Session s;const uint32_t start=UINT32_MAX-500;TEST_ASSERT_TRUE(s.request(start,false,false));s.state=Step::Serve;TEST_ASSERT_FALSE(s.noteMediaProgress(start+539000));TEST_ASSERT_EQUAL_UINT32(61,s.seconds(start+539000));TEST_ASSERT_TRUE(s.noteMediaProgress(start+540000));TEST_ASSERT_EQUAL_UINT32(660,s.seconds(start+540000));TEST_ASSERT_FALSE(s.noteMediaProgress(start+1199000));TEST_ASSERT_TRUE(s.next(start+1199000,false,true,false,true)==Step::Close);s.finish();s.request(start,false,false);s.state=Step::Serve;TEST_ASSERT_FALSE(s.noteMediaProgress(start+600000));}
void testCancelAndAlarmWinEvenOnAdmissionTurn() {
  for (int reason = 0; reason < 2; ++reason) {
    for (int serving = 0; serving < 2; ++serving) {
      Session s;
      s.request(42, false, false);
      if (serving) s.state = Step::Serve;
      TEST_ASSERT_TRUE(s.next(43, true, reason == 0, reason == 1) == Step::Close);
      s.finish();
      TEST_ASSERT_EQUAL_UINT32(0, s.started);
      TEST_ASSERT_TRUE(s.next(44, true, false, false) == Step::Idle);
      TEST_ASSERT_TRUE(s.request(45, false, false));
    }
  }
}

void testExclusiveLeaseAndRecovery() {
  NetworkLease lease;
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Ntfy));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Setup));
  TEST_ASSERT_TRUE(lease.release(NetworkOwner::Ntfy));
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Setup));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Ota));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Immich));
  TEST_ASSERT_TRUE(lease.release(NetworkOwner::Setup));
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Immich));
}

Route parse(const char* input) {
  char request[256];
  std::strcpy(request, input);
  return route(request);
}

void testPortalRoutes() {
  char extension[]="POST /extend HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\nX-Session: abc\r\nContent-Length: 0\r\n\r\n";
  TEST_ASSERT_TRUE(route(extension,"abc")==Route::Extend);
  TEST_ASSERT_TRUE(route(extension,"wrong")==Route::Reject);
  TEST_ASSERT_TRUE(parse("GET /progress HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n")==Route::Progress);
  TEST_ASSERT_TRUE(parse("POST /extend HTTP/1.1\r\nHost: 192.168.4.1\r\nOrigin: http://192.168.4.1\r\n\r\n")==Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n") == Route::Status);
  TEST_ASSERT_TRUE(parse("GET /probe HTTP/1.1\r\nHost: probe.test\r\n\r\n") == Route::Redirect);
  TEST_ASSERT_TRUE(parse("POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                         "Origin: http://192.168.4.1\r\nContent-Length: 0\r\n\r\n") == Route::Close);
  TEST_ASSERT_TRUE(parse("POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n") == Route::Reject);
  TEST_ASSERT_TRUE(parse("POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                         "Origin: http://other.test\r\n\r\n") == Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\nHost: other\r\n\r\n") == Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\nbody") == Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\nTransfer-Encoding: chunked\r\n\r\n") == Route::Reject);
}

void testBoundedAuthenticatedEdits() {
  char request[512] = "POST /wifi HTTP/1.1\r\nHost: 192.168.4.1\r\n"
    "Origin: http://192.168.4.1\r\nContent-Type: application/x-www-form-urlencoded\r\n"
    "X-Session: abc\r\nContent-Length: 4\r\n\r\na=";
  TEST_ASSERT_TRUE(route(request, "abc") == Route::More);
  std::strcat(request, "42");
  TEST_ASSERT_TRUE(route(request, "abc") == Route::Edit);
  TEST_ASSERT_TRUE(route(request, "wrong") == Route::Reject);
  TEST_ASSERT_TRUE(parse("POST /wifi HTTP/1.1\r\nHost: 192.168.4.1\r\n"
      "Origin: http://192.168.4.1\r\nContent-Length: 513\r\n\r\n") == Route::Reject);
  char bad[] = "ssid=bad%00name", truncated[] = "ssid=%", repeated[] = "a=1&a=2";
  TEST_ASSERT_FALSE(Form{}.parse(bad));
  TEST_ASSERT_FALSE(Form{}.parse(truncated));
  TEST_ASSERT_FALSE(Form{}.parse(repeated));
}

void testProfileSelectionAndCapacity() {
  wificonfig::Profiles list;
  wificonfig::Profile item;
  wificonfig::Round round;
  TEST_ASSERT_EQUAL(-1, round.next(list));
  for (int i=0; i<10; ++i) {
    item.ssid[0]='A'+i;
    item.hidden = i==0;
    TEST_ASSERT_TRUE(list.put(item,false));
  }
  item.ssid[0]='K';
  TEST_ASSERT_FALSE(list.put(item,false));
  TEST_ASSERT_FALSE(list.put(list.items[0],false));
  round.observe(list,"B",-85);
  round.observe(list,"C",-42);
  round.observe(list,"C",-90);
  round.observe(list,"other",-10);
  TEST_ASSERT_EQUAL(9,round.next(list));
  TEST_ASSERT_EQUAL(2,round.next(list));
  TEST_ASSERT_EQUAL(1,round.next(list));
  TEST_ASSERT_EQUAL(0,round.next(list));
  TEST_ASSERT_EQUAL(-1,round.next(list));
  TEST_ASSERT_TRUE(list.remove("B"));
  TEST_ASSERT_EQUAL_STRING("J",list.items[list.preferred].ssid);
  TEST_ASSERT_TRUE(list.put(item,false));
}

void testPasswordIntentAndDeletion() {
  wificonfig::Profiles list;
  WifiEdit edit;
  char add[]="op=add&ssid=A%26B+1&mode=replace&password=0123%2B567&hidden=1";
  TEST_ASSERT_TRUE(edit.prepare(add,list)==Result::Testing);
  TEST_ASSERT_EQUAL_STRING("A&B 1",edit.candidate.ssid);
  TEST_ASSERT_EQUAL_STRING("0123+567",edit.candidate.password);
  TEST_ASSERT_EQUAL(0,list.count);
  TEST_ASSERT_TRUE(list.put(edit.candidate,false));
  char keep[]="op=edit&ssid=A%26B+1&mode=keep&password=&hidden=0";
  TEST_ASSERT_TRUE(edit.prepare(keep,list)==Result::Testing);
  TEST_ASSERT_EQUAL_STRING("0123+567",edit.candidate.password);
  char empty[]="op=edit&ssid=A%26B+1&mode=replace&password=&hidden=0";
  TEST_ASSERT_TRUE(edit.prepare(empty,list)==Result::Invalid);
  char open[]="op=edit&ssid=A%26B+1&mode=open&password=&hidden=0";
  TEST_ASSERT_TRUE(edit.prepare(open,list)==Result::Testing);
  TEST_ASSERT_EQUAL_STRING("",edit.candidate.password);
  char unconfirmed[]="op=delete&ssid=A%26B+1";
  TEST_ASSERT_TRUE(edit.prepare(unconfirmed,list)==Result::Invalid);
  char remove[]="op=delete&ssid=A%26B+1&confirm=yes";
  TEST_ASSERT_TRUE(edit.prepare(remove,list)==Result::Removed);
  TEST_ASSERT_TRUE(list.remove(edit.candidate.ssid));
  TEST_ASSERT_EQUAL(0,list.count);
}

void testProtectedServiceRoutes() {
  char request[512] = "POST /settings HTTP/1.1\r\nHost: 192.168.4.1\r\n"
    "Origin: http://192.168.4.1\r\nX-Session: abc\r\n"
    "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: 9\r\n\r\nop=can";
  TEST_ASSERT_TRUE(route(request,"abc")==Route::More);
  std::strcat(request,"cel");
  TEST_ASSERT_TRUE(route(request,"abc")==Route::Configure);
  TEST_ASSERT_TRUE(route(request,"expired")==Route::Reject);
  std::strstr(request,"http://192")[7]='2';
  TEST_ASSERT_TRUE(route(request,"abc")==Route::Reject);
  TEST_ASSERT_TRUE(parse("GET /settings HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n")==Route::Settings);
  TEST_ASSERT_FALSE(parse("GET /settings HTTP/1.1\r\nHost: other\r\n\r\n")==Route::Settings);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(testProtectedServiceRoutes);
  RUN_TEST(testOnlyLocalRequestCanStartAfterDrain);
  RUN_TEST(testHardDeadlineIncludesWaitAndSurvivesWrap);
  RUN_TEST(testRepeatedExtensionAndBoundedTransferGrace);
  RUN_TEST(testAutomaticMediaProgressExtension);
  RUN_TEST(testCancelAndAlarmWinEvenOnAdmissionTurn);
  RUN_TEST(testExclusiveLeaseAndRecovery);
  RUN_TEST(testPortalRoutes);
  RUN_TEST(testBoundedAuthenticatedEdits);
  RUN_TEST(testProfileSelectionAndCapacity);
  RUN_TEST(testPasswordIntentAndDeletion);
  return UNITY_END();
}
