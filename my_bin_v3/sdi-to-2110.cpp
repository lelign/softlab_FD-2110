#include "V4L2Device.hpp"
#include "forward-v4l2-ioctl.h"
#include <arpa/inet.h>
#include <csignal>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <queue>

static bool shouldStop = false;
void stopSignal(int sig) { if (sig == SIGTERM || sig == SIGINT) shouldStop = true; }

v4l2_format setupFormat(V4L2Device& dev) {
    v4l2_format fmt = dev.getFormat();
    fmt.fmt.pix_mp.field = V4L2_FIELD_ALTERNATE;
    fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_UYVY;
    return dev.setFormat(fmt);
}

int main(int argc, char** argv) {
    if (argc != 5) {
        std::cout << "Usage: " << argv[0] << " in_sdi_dev out_2110_dev video_addr video_port\n";
        return 0;
    }
    std::string s1 = argv[1]; V4L2Device in(s1);
    std::string s2 = argv[2]; V4L2Device out(s2);
    if (!in.isOpen() || !out.isOpen()) {
        std::cerr << "Cannot open video devices\n";
        return -1;
    }

    struct v4l2_forward_stream_address addr{};
    struct in_addr in4{};
    inet_pton(AF_INET, argv[3], &in4);
    uint8_t* p = (uint8_t*)&in4.s_addr;
    for (int i = 0; i < 4; i++) addr.ipv6[12 + i] = p[i];
    addr.ipv6[10] = 0xFF; addr.ipv6[11] = 0xFF;
    addr.port = std::stoul(argv[4]);

    struct v4l2_control ctl{};
    ctl.id = V4L2_CID_FORWARD_FD2110_STREAM_SOURCE_PORT;
    ctl.value = 10001;
    out.ioctl(VIDIOC_S_CTRL, &ctl);

    struct v4l2_ext_control ex_ctl{};
    struct v4l2_ext_controls ex_ctls{};
    ex_ctl.id = V4L2_CID_FORWARD_FD2110_STREAM_ADDRESS;
    ex_ctl.size = sizeof(addr);
    ex_ctl.ptr = &addr;
    ex_ctls.ctrl_class = V4L2_CTRL_ID2CLASS(V4L2_CID_FORWARD_FD2110_STREAM_ADDRESS);
    ex_ctls.count = 1;
    ex_ctls.controls = &ex_ctl;
    if (out.ioctl(VIDIOC_S_EXT_CTRLS, &ex_ctls) < 0) {
        std::cerr << "Failed to set TX stream address: " << out.errorString() << "\n";
        return -1;
    }

    signal(SIGTERM, stopSignal);
    signal(SIGINT, stopSignal);

    auto outFmt = setupFormat(out);
    auto inFmt = setupFormat(in);

    in.requestBuffers(8);
    out.requestBuffers(4);
    for (auto b : in.buffers()) in.queueBuffer(b);
    for (auto b : out.buffers()) {
        b->v4l2buf().field = (b->v4l2buf().index % 2) ? V4L2_FIELD_BOTTOM : V4L2_FIELD_TOP;
        memset(b->data(0), 0x80, outFmt.fmt.pix_mp.plane_fmt[0].sizeimage);
        out.queueBuffer(b);
    }

    int inType = in.type(), outType = out.type();
    in.ioctl(VIDIOC_STREAMON, &inType);
    out.ioctl(VIDIOC_STREAMON, &outType);

    std::queue<V4L2Device::BufferPtr> inQ, outQ; v4l2_field expectedField = V4L2_FIELD_TOP;
    pollfd pfd[2] = {{in.fd(), POLLIN, 0}, {out.fd(), POLLOUT, 0}};
    uint64_t frames = 0;

    while (!shouldStop) {
        poll(pfd, 2, 100);
        if (pfd[0].revents & POLLIN) inQ.push(in.dequeueBuffer());
        if (pfd[1].revents & POLLOUT) outQ.push(out.dequeueBuffer());

        while (!inQ.empty() && inQ.front()->v4l2buf().field != expectedField) {
            in.queueBuffer(inQ.front()); inQ.pop();
        }
        if (!inQ.empty() && !outQ.empty()) {
            auto ob = outQ.front(); outQ.pop();
            auto ib = inQ.front(); inQ.pop();
            expectedField = (expectedField == V4L2_FIELD_TOP) ? V4L2_FIELD_BOTTOM : V4L2_FIELD_TOP;
            size_t sz = std::min(ob->length(0), ib->length(0));
            memcpy(ob->data(0), ib->data(0), sz);
            ob->v4l2buf().field = ib->v4l2buf().field; ob->v4l2buf().m.planes[0].bytesused = sz;
            out.queueBuffer(ob);
            in.queueBuffer(ib);
            if (++frames % 25 == 0)
                std::cout << "TX forwarded " << frames << " frames (" << sz << " bytes)\n";
        }
        while (inQ.size() >= 4) { in.queueBuffer(inQ.front()); inQ.pop(); }
        while (outQ.size() >= 2) { out.queueBuffer(outQ.front()); outQ.pop(); }
    }

    out.ioctl(VIDIOC_STREAMOFF, &outType);
    in.ioctl(VIDIOC_STREAMOFF, &inType);
    return 0;
}
