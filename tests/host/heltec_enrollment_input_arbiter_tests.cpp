#include "esp_stub.hpp"
#include "heltec_enrollment_input_arbiter.hpp"
#include "heltec_v4_oled.hpp"
#include "opentrail/enrollment_review_device_port.hpp"
#include "opentrail/enrollment_session_review_device_port.hpp"
#include <cassert>
#include <iostream>
#include <optional>
#include <type_traits>
using namespace opentrail::target::heltec_v4_bench;
using namespace opentrail::security_evaluation;
using Event=opentrail::companion::CompanionFactoryResetGestureEvent;
using Phase=opentrail::companion::CompanionFactoryResetGesturePhase;
namespace stub=heltec_oled_stub;
static_assert(std::is_same_v<decltype(FingerprintReviewContext{}.boot),InvitationToken>);
static_assert(static_cast<unsigned>(InvitationRole::initiator)==1 && static_cast<unsigned>(InvitationRole::responder)==2);
// D-271: the review page approver bound with the context. It records what the
// arbiter tells it and answers as the test says.
struct Approver final : EnrollmentReviewApprover {
    bool approve{false},refuse{false},accept_show{true};
    std::uint64_t revision{},asked_revision{},asked_ms{};std::int64_t shown_at_us{-1};
    unsigned shows{},ends{},asks{},refusal_asks{};FingerprintReviewFrame frame{};
    bool shown(const FingerprintReviewFrame& f) override {++shows;frame=f;revision=f.revision;shown_at_us=stub::state.now_us;return accept_show;}
    bool approved(std::uint64_t r,std::uint64_t now) override {++asks;asked_revision=r;asked_ms=now;return approve && r==revision;}
    bool refused(std::uint64_t r,std::uint64_t) override {++refusal_asks;return refuse && r==revision;}
    void ended() override {++ends;revision=0;}
};
struct Fixture {
    HeltecV4Oled oled;StartupDisplayOwner display{oled};HeltecEnrollmentInputArbiter io{display};Approver approver;
    EnrollmentReviewDevicePort port{io};std::optional<EnrollmentFingerprintReview> owner;
    FingerprintReviewContext context{};InvitationKey local{},peer{};
    Fixture(){stub::reset();stub::state.now_us=0;assert(display.start());assert(io.initialize());tick(40,false);
        context.boot.fill(7);context.generation=3;context.request=5;local.fill(1);peer.fill(2);}
    Event tick(std::uint64_t at,bool down){stub::state.now_us=static_cast<std::int64_t>(at*1000);stub::state.button_level=down?0:1;return io.poll();}
    bool start(){if(!io.bind_admitted_context(context,&approver)||!port.acquire())return false;
        owner.emplace(port,local,InvitationRole::initiator,9);return owner->begin(peer)&&owner->show_peer();}
    bool review(std::uint64_t at,bool approved){tick(at,false);approver.approve=approved;return owner->poll();}
};
int main(){unsigned groups=0;
    {Fixture f;const auto before=stub::state.gpio_reads;assert(f.start());assert(stub::state.gpio_reads==before+2);const auto gpio=stub::state.gpio_reads,clock=stub::state.clock_reads;
     for(unsigned i=0;i<10;++i){EnrollmentDeviceObservation o{};assert(f.io.observe(o));assert(o.context==f.context && o.lease && o.display_revision==2);}
     assert(stub::state.gpio_reads==gpio && stub::state.clock_reads==clock);
     // D-271: the bound approver saw both pages after they were drawn and is
     // asked for exactly the page on screen, at the sampled time.
     assert(f.approver.shows==2 && f.approver.frame.revision==2 && f.approver.frame.peer_page && f.approver.frame.subject==f.peer);
     assert(f.approver.ends==1); // binding starts the approver afresh
     assert(f.review(60,false));assert(f.approver.asked_revision==2 && f.approver.asked_ms==60);
     assert(f.review(80,false));assert(f.review(100,true));
     std::optional<ReviewedEnrollmentIdentity> reviewed;assert(f.owner->take_review(reviewed)&&reviewed);
     f.port.cancel();assert(f.io.status().phase==Phase::awaiting_initial_release);
     assert(f.approver.ends==2); // release ends the approver
     f.tick(2000,false);assert(f.io.status().phase==Phase::awaiting_initial_release); // Old release time is unusable.
     f.tick(2039,false);assert(f.io.status().phase==Phase::awaiting_initial_release);
     f.tick(2040,false);assert(f.io.status().phase==Phase::idle);
     assert(!f.io.bind_admitted_context(f.context));++groups;}
    // No approval never confirms, whatever the button did.
    {Fixture f;f.tick(41,true);assert(f.start());assert(f.review(2000,false));assert(f.review(2020,false));
     f.tick(2040,true);assert(f.owner->poll());f.tick(3100,false);assert(f.owner->poll());
     std::optional<ReviewedEnrollmentIdentity> no;assert(!f.owner->take_review(no)&&!no);++groups;}
    {Fixture f;assert(f.io.bind_admitted_context(f.context,&f.approver)&&f.port.acquire());
     f.owner.emplace(f.port,f.local,InvitationRole::initiator,9);assert(f.owner->begin(f.peer));
     bool once=false;stub::state.on_draw=[&]{if(!once){once=true;stub::state.now_us+=1000000;}};
     f.approver.approve=true;
     assert(f.owner->show_peer());
     // The approver learns the PEER page only once the slow frame is visible.
     assert(f.approver.revision==2 && f.approver.shown_at_us>=1040000);
     assert(f.port.sample().approved);f.approver.approve=false;assert(!f.port.sample().approved);
     f.tick(1060,false);f.approver.approve=true;assert(f.port.sample().approved && f.approver.asked_ms==1060);++groups;}
    {Fixture f;assert(f.io.bind_admitted_context(f.context,&f.approver)&&f.port.acquire());f.owner.emplace(f.port,f.local,InvitationRole::initiator,9);assert(f.owner->begin(f.peer));
     bool once=false;stub::state.on_draw=[&]{if(!once){once=true;stub::state.now_us+=1000000;stub::state.button_level=0;}};
     assert(f.owner->show_peer());EnrollmentDeviceObservation o{};assert(f.io.observe(o)&&o.now_ms==1040&&o.button_down&&!o.approved);
     // The button is not asked: a held button neither approves nor blocks it.
     f.approver.approve=true;assert(f.io.observe(o)&&o.button_down&&o.approved&&o.display_revision==2);
     f.tick(1060,false);assert(f.port.sample().approved);++groups;}
    {Fixture f;assert(f.start());const auto lease=f.display.enrollment_review_status().lease;
     f.tick(80,true);f.tick(120,true);f.tick(10070,true);
     FingerprintReviewFrame frame{};frame.local_role=InvitationRole::initiator;frame.peer_page=true;frame.group=9;frame.revision=3;
     for(auto& row:frame.digits)for(unsigned i=0;i<16;++i)row[i]='A';
     bool once=false;stub::state.on_draw=[&]{if(!once){once=true;stub::state.now_us+=20000;}};
     const auto ends=f.approver.ends;
     assert(!f.port.show(frame));assert(!f.display.enrollment_review_status().lease);
     assert(f.approver.ends>ends && f.approver.revision==0); // the preempt ended the approver
     assert(f.io.status().phase==Phase::prompt_while_held);const auto visible=stub::state.frames.back();
     assert(!f.io.release(lease));assert(stub::state.frames.back()==visible); // DevicePort already consumed exact preemption cleanup.
     assert(f.tick(10100,true)==Event::prompt_requested);++groups;}
    {Fixture f;assert(f.tick(80,true)==Event::none);f.tick(120,true);assert(f.tick(10080,true)==Event::prompt_requested);
     assert(!f.io.bind_admitted_context(f.context));auto stale=f.io.generation();f.tick(10100,false);f.tick(10140,false);
     assert(f.io.cancel(stale)==Event::none&&f.io.status().phase==Phase::confirmation_ready);
     f.tick(10200,true);f.tick(10240,true);f.tick(10300,false);assert(f.tick(10340,false)==Event::commit_requested);
     const auto exact=f.io.generation();assert(f.io.cancel(exact)==Event::none&&f.io.status().phase==Phase::commit_requested);
     assert(!f.io.rearm_after_noncommit(stale));assert(f.io.rearm_after_noncommit(exact));assert(!f.io.rearm_after_noncommit(exact));
     f.tick(20000,false);assert(f.io.status().phase==Phase::awaiting_initial_release);f.tick(20040,false);assert(f.io.status().phase==Phase::idle);++groups;}
    {Fixture f;f.tick(80,true);f.tick(120,true);assert(f.tick(10080,true)==Event::prompt_requested);
     const auto token=f.io.generation();const auto reads=stub::state.gpio_reads;assert(f.io.cancel(token)==Event::prompt_cancelled);
     assert(f.io.cancel(token)==Event::none&&stub::state.gpio_reads==reads);f.tick(10100,true);f.tick(20100,true);
     assert(f.io.status().phase==Phase::awaiting_initial_release);f.tick(20101,false);f.tick(20141,false);assert(f.io.status().phase==Phase::idle);++groups;}
    {Fixture f;assert(f.display.show_pairing_pin({'1','2','3','4','5','6'}));assert(f.io.bind_admitted_context(f.context,&f.approver));
     assert(!f.port.acquire());assert(!f.display.enrollment_review_status().lease);++groups;}
    {Fixture f;assert(f.start());const auto stale=f.io.generation();f.tick(100,false);assert(f.io.cancel(stale)==Event::none);
     assert(f.owner->poll());f.tick(99,false);EnrollmentDeviceObservation o{};assert(!f.io.observe(o));assert(f.io.generation()==0);
     assert(!f.owner->poll());assert(!f.io.rearm_after_noncommit(stale));++groups;}
    {Fixture f;assert(f.start());stub::state.now_us=-1;assert(f.io.poll()==Event::none);EnrollmentDeviceObservation o{};
     assert(!f.io.observe(o)&&!f.display.enrollment_review_status().lease);assert(!f.owner->poll());++groups;}
    {Fixture f;assert(f.start());stub::state.button_level=2;assert(f.io.poll()==Event::none);EnrollmentDeviceObservation o{};
     assert(!f.io.observe(o));assert(!f.owner->poll());++groups;}
    {Fixture f;assert(f.start());const auto ends=f.approver.ends;stub::state.draw_failures=1;assert(!f.owner->show_local());assert(!f.display.status().available);
     assert(!f.display.enrollment_review_status().lease);assert(f.approver.ends>ends);++groups;}
    {Fixture f;assert(f.start());bool once=false;stub::state.on_draw=[&]{if(!once){once=true;EnrollmentDeviceObservation o{};assert(!f.io.observe(o));}};
     assert(!f.owner->show_local());assert(!f.display.enrollment_review_status().lease);assert(f.io.generation()==0);
     const auto reads=stub::state.gpio_reads;f.tick(100,false);assert(stub::state.gpio_reads==reads);++groups;}
    {stub::reset();stub::state.fail_input_config=true;HeltecV4Oled oled;StartupDisplayOwner display(oled);HeltecEnrollmentInputArbiter io(display);
     assert(!io.initialize());assert(io.generation()==0);assert(io.cancel(0)==Event::none&&!io.rearm_after_noncommit(0));
     EnrollmentDeviceObservation o{};assert(!io.observe(o));assert(stub::state.gpio_reads==0);++groups;}
    for(bool conceal_failure:{false,true}) {Fixture f;assert(f.start());const auto lease=f.display.enrollment_review_status().lease;
     f.tick(80,true);f.tick(120,true);stub::state.draw_failures=1;
     if(conceal_failure){stub::state.fail_all_draws=true;stub::state.fail_panel_off=true;stub::state.fail_power_off=true;}
     assert(f.tick(10080,true)==Event::prompt_cancelled);assert(!f.display.status().available);
     assert(!f.io.release(lease));assert(!f.owner->poll());assert(!f.port.reset_handoff_ready());++groups;}
    {Fixture f;assert(f.start());bool once=false;stub::state.on_draw=[&]{if(!once){once=true;stub::state.now_us+=120000000;}};
     assert(!f.owner->show_local());std::optional<ReviewedEnrollmentIdentity> no;assert(!f.owner->take_review(no)&&!no);++groups;}
    // D-271: no approver bound with the context: no page is ever drawn as a
    // review the arbiter would answer for; render refuses and retires the lease.
    {Fixture f;assert(f.io.bind_admitted_context(f.context)&&f.port.acquire());
     f.owner.emplace(f.port,f.local,InvitationRole::initiator,9);assert(!f.owner->begin(f.peer));
     assert(!f.display.enrollment_review_status().lease);assert(f.approver.shows==0);++groups;}
    // An approver that refuses the page (shown() false) ends the review.
    {Fixture f;f.approver.accept_show=false;assert(f.io.bind_admitted_context(f.context,&f.approver)&&f.port.acquire());
     f.owner.emplace(f.port,f.local,InvitationRole::initiator,9);assert(!f.owner->begin(f.peer));
     assert(f.approver.shows==1 && f.approver.ends>=2);assert(!f.display.enrollment_review_status().lease);++groups;}
    // A reset prompt preempts the review: the approver is ended and nothing
    // observed while the prompt is pending is approved.
    {Fixture f;assert(f.start());f.approver.approve=true;
     EnrollmentDeviceObservation o{};assert(f.io.observe(o)&&o.approved);
     const auto ends=f.approver.ends;
     f.tick(80,true);f.tick(120,true);assert(f.tick(10080,true)==Event::prompt_requested);
     assert(f.approver.ends==ends+1 && f.approver.revision==0);
     const auto asks=f.approver.asks;o={};
     if(f.io.observe(o))assert(o.reset_pending && !o.approved && !o.lease && !o.display_revision);
     assert(f.approver.asks==asks);assert(!f.owner->poll());++groups;}
    // Refused: a page the approver says can never be approved ends the review
    // at once (observe fails, the display lease is released and the approver
    // ended); an approved page is never refused.
    {Fixture f;assert(f.start());assert(f.review(60,false));
     f.approver.refuse=true;f.approver.approve=true;EnrollmentDeviceObservation o{};assert(f.io.observe(o)&&o.approved);
     f.approver.approve=false;const auto ends=f.approver.ends;assert(!f.io.observe(o));
     assert(!f.owner->poll());assert(!f.display.enrollment_review_status().lease);assert(f.approver.ends==ends+1);
     std::optional<ReviewedEnrollmentIdentity> no;assert(!f.owner->take_review(no)&&!no);++groups;}
    {Fixture f;assert(f.start());f.approver.refuse=true;assert(!f.owner->poll());
     assert(f.approver.refusal_asks>0 && !f.display.enrollment_review_status().lease);++groups;}
    // Releasing the admitted context unbinds (ends) its approver; a later
    // context bound without one is never answered by the old approver.
    {Fixture f;assert(f.io.bind_admitted_context(f.context,&f.approver));assert(f.approver.ends==1);
     assert(f.io.release_admitted_context(f.context));assert(f.approver.ends==2);
     auto next=f.context;++next.request;assert(f.io.bind_admitted_context(next)&&f.port.acquire());
     f.owner.emplace(f.port,f.local,InvitationRole::initiator,9);assert(!f.owner->begin(f.peer));
     assert(f.approver.shows==0 && f.approver.ends==2);++groups;}
    // ApprovingReviewInput binds its own approver with the context.
    {Fixture f;Approver mine;ApprovingReviewInput input{f.io,mine};EnrollmentReviewDevicePort port{input};
     assert(input.bind_admitted_context(f.context)&&port.acquire());
     EnrollmentFingerprintReview owner(port,f.local,InvitationRole::initiator,9);assert(owner.begin(f.peer)&&owner.show_peer());
     assert(mine.shows==2 && mine.frame.subject==f.peer && f.approver.shows==0 && f.approver.ends==0);
     f.tick(60,false);assert(owner.poll());mine.approve=true;f.tick(80,false);assert(owner.poll());
     std::optional<ReviewedEnrollmentIdentity> reviewed;assert(owner.take_review(reviewed)&&reviewed);
     port.cancel();assert(mine.ends==2);++groups;}
    // D-388: with a quiet display (V1 production) the review runs exactly the
    // same: the approver sees both pages' frames, is asked for the page
    // "on screen" (its revision) and its approval confirms. Approval never
    // depends on the page being drawn.
    {Fixture f;f.display.set_quiet_enrollment_review(true);assert(f.start());
     EnrollmentDeviceObservation o{};assert(f.io.observe(o));assert(o.display_revision==2);
     assert(f.approver.shows==2 && f.approver.frame.revision==2 && f.approver.frame.subject==f.peer);
     assert(f.display.enrollment_review_status().revision==2);
     assert(f.review(60,false));assert(f.review(80,true));
     std::optional<ReviewedEnrollmentIdentity> reviewed;assert(f.owner->take_review(reviewed)&&reviewed);
     f.port.cancel();++groups;}
    // I-552: with a display that never started (as on a board without one) no
    // review binds, however often it is asked. Such a board needs its own port.
    for(const bool started:{true,false}){stub::reset();stub::state.now_us=0;HeltecV4Oled oled;StartupDisplayOwner display{oled};
     HeltecEnrollmentInputArbiter io{display};if(started)assert(display.start());assert(io.initialize());
     AutomaticReviewApprover automatic;ApprovingReviewInput input{io,automatic};unsigned bound=0;
     for(std::uint64_t i=1;i<=50;++i){stub::state.now_us=static_cast<std::int64_t>(i*100000);stub::state.button_level=1;(void)io.poll();
      EnrollmentSessionReviewDevicePort<ApprovingReviewInput> port{input};FingerprintReviewContext context{};
      context.boot.fill(7);context.generation=i;context.request=1;if(port.bind_context(context))++bound;}
     assert(started?bound>0:bound==0);++groups;}
    std::cout<<"PASS "<<groups<<" actual enrollment input arbiter groups\n";
}
