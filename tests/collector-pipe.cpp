#include "collector.hpp"
#include "capture_buffer.hpp"
#include <iostream>
using namespace lab;
#define REQUIRE(x)                                                                                                     \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            cerr << "FAIL line " << __LINE__ << " " << #x << endl;                                                     \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

int wmain() {
    Handle parent(CreateEventW(nullptr, TRUE, TRUE, nullptr));
    REQUIRE(parent.ok());
    {
        // Real pipe and the same independently opened event as the collector.
        Handle reader, writer;
        REQUIRE(CreatePipe(&reader.h, &writer.h, nullptr, DWORD(4 * sizeof(Packet))));
        Handle child(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        const auto name = packetEvent(guid());
        Handle ready(CreateEventW(nullptr, FALSE, FALSE, name.c_str()));
        Handle notify(OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str()));
        Capture client;
        REQUIRE(child.ok() && ready.ok() && notify.ok() && client.stopWake.ok());
        REQUIRE(waitForPacket(child, nullptr, client.stopWake) == WAIT_TIMEOUT);
        PipeWriter sender{writer, parent};
        sender.notification = notify;
        Packet p;
        p.status = PacketNotify;
        for (int i = 1; i <= 2; ++i) {
            REQUIRE(sender.append(p, Frame{double(i), 1}));
            if (i == 1)
                REQUIRE(WaitForSingleObject(ready, 0) == WAIT_TIMEOUT);
            REQUIRE(sender.send(p));
        }
        REQUIRE(waitForPacket(child, ready, client.stopWake) == WAIT_OBJECT_0 + 1);
        REQUIRE(WaitForSingleObject(ready, 0) == WAIT_TIMEOUT);
        DWORD bytes = 0;
        for (int i = 1; i <= 2; ++i) {
            Packet got;
            REQUIRE(ReadFile(reader, &got, sizeof got, &bytes, nullptr) && bytes == sizeof got);
            REQUIRE(got.status == PacketNotify && got.n == 1 && got.frames[0].t == i);
        }
        client.requestStop();
        REQUIRE(client.stop && waitForPacket(child, ready, client.stopWake) == WAIT_OBJECT_0 + 2);
        p.status = 2;
        REQUIRE(sender.send(p));
        REQUIRE(SetEvent(child));
        REQUIRE(waitForPacket(child, ready, client.stopWake) == WAIT_OBJECT_0);
        // A child exit must not discard the queued final packet.
        REQUIRE(PeekNamedPipe(reader, nullptr, 0, nullptr, &bytes, nullptr) && bytes == sizeof p);
        REQUIRE(ReadFile(reader, &p, sizeof p, &bytes, nullptr) && p.status == 2 && !p.n);
    }
    Handle pipe;
    {
        Handle reader;
        REQUIRE(CreatePipe(&reader.h, &pipe.h, nullptr, 0));
    } // Reader disconnected. A signalled parent ends the retry loop immediately.
    {
        PipeWriter writer{pipe, parent};
        Packet p;
        for (size_t i = 1; i < size(p.frames); ++i)
            REQUIRE(writer.append(p, Frame{}));
        REQUIRE(!writer.append(p, Frame{1, 1}));
        REQUIRE(!writer.ok && p.n == size(p.frames));
        // A shutdown drain must leave the full packet untouched.
        REQUIRE(!writer.append(p, Frame{2, 2}));
        REQUIRE(!writer.append(p, Signal{}));
        REQUIRE(p.n == size(p.frames) && p.ns == 0 && p.signals[0].t == 0);
    }
    {
        PipeWriter writer{pipe, parent};
        Packet p;
        for (size_t i = 1; i < size(p.signals); ++i)
            REQUIRE(writer.append(p, Signal{}));
        REQUIRE(!writer.append(p, Signal{}));
        REQUIRE(!writer.ok && p.ns == size(p.signals));
        REQUIRE(!writer.append(p, Signal{}));
        REQUIRE(!writer.append(p, Frame{}));
        REQUIRE(p.ns == size(p.signals) && p.n == 0);
    }
    {
        Handle sink(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                nullptr));
        REQUIRE(sink.ok());
        PipeWriter writer{sink, parent};
        Packet p;
        REQUIRE(writer.append(p, Signal{}));
        for (size_t i = 0; i < size(p.frames); ++i)
            REQUIRE(writer.append(p, Frame{}));
        REQUIRE(writer.ok && !p.n && !p.ns);
        REQUIRE(writer.append(p, Frame{}));
        for (size_t i = 0; i < size(p.signals); ++i)
            REQUIRE(writer.append(p, Signal{}));
        REQUIRE(writer.ok && !p.n && !p.ns);

        // The bounds check also protects a writer handed an already full packet.
        p.n = size(p.frames);
        REQUIRE(!writer.append(p, Frame{}));
        REQUIRE(p.n == size(p.frames));
        PipeWriter other{sink, parent};
        p.n = 0;
        p.ns = size(p.signals);
        REQUIRE(!other.append(p, Signal{}));
        REQUIRE(p.ns == size(p.signals));
    }
    {
        ThreadAliases alias(2);
        REQUIRE(alias(0) == 0);
        REQUIRE(alias(42) == 1 && alias(42) == 1);
        REQUIRE(alias(11) == 2);
        REQUIRE(alias(28) == 0);
        REQUIRE(alias(42) == 1 && alias(11) == 2);
    }
    FocusHistory focus{{5, true}, {20, false}, {90, true}};
    REQUIRE(!focusedThroughout(focus, 1, 10));
    REQUIRE(!focusedThroughout(focus, 10, 20));
    REQUIRE(!focusedThroughout(focus, 30, 70));
    REQUIRE(focusedThroughout(focus, 90, 95));
    Flow flow;
    Frame first, resumed, next, afterGap;
    flow.display(first, 10, 0.5, focus);
    REQUIRE(first.shown == -1);
    // The last discarded Present was in focus at 95, but the last display was at 10.
    REQUIRE(focusedThroughout(focus, 95, 99));
    flow.display(resumed, 100, 0.5, focus);
    REQUIRE(resumed.shown == -1 && resumed.flags == 0);
    flow.display(next, 110, 0.5, focus);
    REQUIRE(next.shown == 5);
    flow.markGap();
    flow.display(afterGap, 120, 0.5, focus);
    REQUIRE(flow.gap && afterGap.shown == -1);
    {
        LivePreview preview;
        vector<Frame> frames{{1, 1}, {2, 1}};
        preview.publish(frames);
        REQUIRE(preview.snapshot().empty());
        preview.show(true);
        preview.publish(frames);
        REQUIRE(preview.snapshot().size() == 2);
        preview.show(false);
        REQUIRE(preview.snapshot().empty());
        for (int i = 3; i <= 40000; ++i)
            frames.push_back({double(i), 1});
        preview.publish(frames);
        REQUIRE(preview.snapshot().empty() && frames.size() == 40000);
        preview.show(true);
        preview.publish(frames);
        auto tail = preview.snapshot();
        REQUIRE(tail.size() == 7001 && tail.front().t == 33000 && tail.back().t == 40000);
        preview.show(true);
        frames.push_back({40001, 1});
        preview.publish(frames);
        preview.publish(frames);
        tail = preview.snapshot();
        REQUIRE(tail.size() == 7001 && tail.front().t == 33001 && tail.back().t == 40001);
        for (int i = 1; i <= 20000; ++i)
            frames.push_back({40001 + i * .2, .2});
        preview.publish(frames);
        REQUIRE(preview.snapshot().size() == 16384 && frames.size() == 60001);
        preview.show(false);
        REQUIRE(preview.snapshot().empty());
    }
    {
        Run run;
        CaptureBuffer buffer{run, 3, 1};
        REQUIRE(buffer.signal(Signal{}));
        REQUIRE(!buffer.signal(Signal{}));
        Frame batch[] = {{10, 1}, {11, 1}};
        buffer.frames(batch, 0);
        REQUIRE(run.frames.size() == 2 && !buffer.droppedFrames);
        buffer.frames(batch, 0);
        buffer.finish();
        REQUIRE(run.frames.size() == 3 && run.signals.size() == 1);
        REQUIRE(run.lost == 2 && incomplete(run) && !(run.frames[2].flags & Gap));
    }
    {
        Run run;
        CaptureBuffer buffer{run};
        Frame early[] = {{1, 1}, {3900, 1}, {2, 1}};
        early[2].stream = 2;
        Frame delayed[] = {{4000, 1}, {4, 1}};
        delayed[1].stream = 2;
        buffer.frames(early, 0);
        buffer.frames(delayed, 1);
        Frame more[] = {{8000, 1}};
        buffer.frames(more, 1);
        buffer.frames({}, 2);
        buffer.finish();
        REQUIRE(run.lost == 2 && run.frames.size() == 6);
        REQUIRE(!run.frames[0].flags && run.frames[1].flags == Gap && !run.frames[2].flags);
        REQUIRE(run.frames[3].flags == Gap && run.frames[4].flags == Gap && run.frames[5].flags == Gap);
    }
    return 0;
}
