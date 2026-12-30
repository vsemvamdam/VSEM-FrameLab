#include "compat.hpp"
#include "present_flags.hpp"
#include "PresentData/ETW/Intel_PresentMon.h"
#include <iostream>

#define REQUIRE(x)                                                                                                     \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::cerr << "FAIL line " << __LINE__ << " " << #x << std::endl;                                           \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static EVENT_HEADER header(uint32_t pid, uint32_t qpc) {
    EVENT_HEADER hdr{};
    hdr.ProcessId = pid;
    hdr.ThreadId = pid + 100;
    hdr.TimeStamp.QuadPart = qpc;
    return hdr;
}

static std::shared_ptr<PresentEvent> flip(PMTraceConsumer &pm, uint32_t pid, uint32_t qpc, bool stop = true) {
    pm.RuntimePresentStart(Runtime::DXGI, header(pid, qpc), 1, 0, 0);
    auto event = pm.HandleDxgkFlip(header(pid, qpc + 1));
    pm.HandleDxgkQueueSubmit(header(pid, qpc + 2), 1, qpc, 0, true, false);
    if (stop)
        pm.RuntimePresentStop(Runtime::DXGI, header(pid, qpc + 3), S_OK);
    pm.HandleDxgkQueueComplete(qpc + 4, 1, qpc);
    return event;
}

int wmain() {
    REQUIRE(lab::presentFlags(PresentResult::Presented, true) == 0);
    REQUIRE(lab::presentFlags(PresentResult::Presented, false) == lab::Unknown);
    REQUIRE(lab::presentFlags(PresentResult::Unknown, false) == (lab::Unknown | lab::Dropped));
    REQUIRE(lab::presentFlags(PresentResult::Discarded, true) == lab::Dropped);
    REQUIRE(!(lab::presentFlags(PresentResult::Unknown, false) & lab::Skip));
    std::vector<std::shared_ptr<PresentEvent>> events;
    for (bool notify : {true, false}) {
        PMTraceConsumer pm(8);
        REQUIRE(pm.mSignalEventsReady && pm.mEnableProcessProvider);
        pm.mSignalEventsReady = notify;
        pm.mEnableProcessProvider = false;
        flip(pm, 11, 10);
        REQUIRE(WaitForSingleObject(pm.hEventsReadyEvent, 0) == (notify ? WAIT_OBJECT_0 : WAIT_TIMEOUT));
        pm.DequeuePresentEvents(events);
        REQUIRE(events.size() == 1 && events[0]->StartupDiscard);
        auto next = flip(pm, 11, 50);
        REQUIRE(WaitForSingleObject(pm.hEventsReadyEvent, 0) == (notify ? WAIT_OBJECT_0 : WAIT_TIMEOUT));
        pm.DequeuePresentEvents(events);
        REQUIRE(events.size() == 1 && events[0] == next && !next->IsLost);
        REQUIRE(!pm.mNumOverflowedPresents);
    }
    for (bool dwmFirst : {true, false}) {
        PMTraceConsumer pm(8);
        // Choose roles after insertion so the test covers both unordered_map traversal orders.
        pm.mOrderedPresentsByProcessId.try_emplace(11);
        pm.mOrderedPresentsByProcessId.try_emplace(22);
        auto first = pm.mOrderedPresentsByProcessId.begin()->first;
        auto second = first == 11 ? 22u : 11u;
        auto app = dwmFirst ? second : first;
        auto dwm = dwmFirst ? first : second;
        pm.DwmProcessId = dwm;
        pm.DwmPresentThreadId = header(dwm, 0).ThreadId;

        pm.RuntimePresentStart(Runtime::DXGI, header(app, 10), 1, 0, 0);
        using Model = Microsoft_Windows_DxgKrnl::PresentModel;
        pm.HandleDxgkPresentHistory(header(app, 11), 42, 0, Model::D3DKMT_PM_REDIRECTED_FLIP);
        pm.RuntimePresentStop(Runtime::DXGI, header(app, 12), S_OK);
        pm.HandleDxgkPresentHistoryInfo(header(app, 13), 42);
        REQUIRE(pm.mPresentsWaitingForDWM.size() == 1);
        auto composed = pm.mPresentsWaitingForDWM.front();
        auto desktop = flip(pm, dwm, 20);
        pm.DequeuePresentEvents(events);
        REQUIRE(events.size() == 2 && events[0] == composed && events[1] == desktop);
        REQUIRE(composed->StartupDiscard && desktop->StartupDiscard);
        REQUIRE(composed->IsLost && desktop->IsLost);
        auto next = flip(pm, app, 30);
        pm.DequeuePresentEvents(events);
        REQUIRE(events.size() == 1 && events[0] == next && !next->StartupDiscard && !next->IsLost);
    }

    for (bool missingStop : {false, true}) {
        PMTraceConsumer pm(8);
        pm.mTrackFrameType = true;
        pm.mDeferralTimeLimit = 100;
        flip(pm, 11, 10);
        pm.DequeuePresentEvents(events);
        REQUIRE(events.size() == 1 && events[0]->StartupDiscard);

        Intel_PresentMon::PresentFrameType_Info_Props props{7, Intel_PresentMon::FrameType::Original};
        EVENT_RECORD record{};
        record.EventHeader = header(11, 99);
        record.EventHeader.EventDescriptor.Id = Intel_PresentMon::PresentFrameType_Info::Id;
        record.UserData = &props;
        record.UserDataLength = sizeof props;
        pm.HandleIntelPresentMonEvent(&record);
        auto deferred = flip(pm, 11, 100, !missingStop);
        REQUIRE(deferred && deferred->WaitingForFrameId && deferred->WaitingForPresentStop == missingStop);

        // A frame from another process cannot resolve the original FrameId.
        auto atLimit = flip(pm, 22, 200);
        pm.DequeuePresentEvents(events);
        REQUIRE(events.empty() && deferred->WaitingForFrameId);
        auto beyondLimit = flip(pm, 22, 210);
        pm.DequeuePresentEvents(events);
        REQUIRE(events.size() == 3 && events[0] == deferred && events[1] == atLimit && events[2] == beyondLimit);
        REQUIRE(!deferred->WaitingForFrameId && !deferred->WaitingForPresentStop);
        REQUIRE(deferred->IsLost == missingStop && !atLimit->IsLost && !beyondLimit->IsLost);
        REQUIRE(pm.mNumOverflowedPresents == 0);
    }
    return 0;
}
