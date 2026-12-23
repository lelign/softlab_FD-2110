#include "V4L2Device.hpp"
#include "forward-v4l2-ioctl.h"
#include <arpa/inet.h>
#include <csignal>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <poll.h>
#include <queue>
#include <sys/socket.h>
#include <unistd.h>

static bool shouldStop = false;
void stopSignal(int sig) { if (sig == SIGTERM || sig == SIGINT) shouldStop = true; }

v4l2_format setupFormat(V4L2Device& dev) {
    v4l2_format fmt = dev.getFormat();
    fmt.fmt.pix_mp.field = V4L2_FIELD_ALTERNATE;
    fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_UYVY;
    return dev.setFormat(fmt);
}

int main(int argc, char** argv) {
    if (argc != 6) {
        std::cout << "Usage: " << argv[0] << " in_2110_dev out_sdi_dev video_addr video_port local_sfp_ip\n";
        return 0;
    }
    std::string s1 = argv[1], s2 = argv[2];
    V4L2Device in(s1);
    V4L2Device out(s2);
    if (!in.isOpen() || !out.isOpen()) return -1;

    struct v4l2_control ctl{};
    ctl.id = V4L2_CID_FORWARD_FD2110_STREAM_TYPE;
    ctl.value = V4L_FORWARD_FD2110_STREAM_ST2110_20;
    in.ioctl(VIDIOC_S_CTRL, &ctl);

    ctl.id = V4L2_CID_FORWARD_FD2110_STREAM_COLOR;
    ctl.value = V4L_FORWARD_FD2110_STREAM_COLOR_YCBCR422;
    in.ioctl(VIDIOC_S_CTRL, &ctl);

    ctl.id = V4L2_CID_FORWARD_FD2110_STREAM_BPC;
    ctl.value = V4L_FORWARD_FD2110_STREAM_BPC_10BIT;
    in.ioctl(VIDIOC_S_CTRL, &ctl);

    struct v4l2_forward_stream_address addr{};
    struct in_addr in4{};
    inet_pton(AF_INET, argv[3], &in4);
    uint8_t* p = (uint8_t*)&in4.s_addr;
    for (int i = 0; i < 4; i++) addr.ipv6[12 + i] = p[i];
    addr.ipv6[10] = 0xFF; addr.ipv6[11] = 0xFF;
    addr.port = std::stoul(argv[4]);

    struct v4l2_ext_control ex_ctl{};
    struct v4l2_ext_controls ex_ctls{};
    ex_ctl.id = V4L2_CID_FORWARD_FD2110_STREAM_ADDRESS;
    ex_ctl.size = sizeof(addr);
    ex_ctl.ptr = &addr;
    ex_ctls.ctrl_class = V4L2_CTRL_ID2CLASS(V4L2_CID_FORWARD_FD2110_STREAM_ADDRESS);
    ex_ctls.count = 1;
    ex_ctls.controls = &ex_ctl;
    if (in.ioctl(VIDIOC_S_EXT_CTRLS, &ex_ctls) < 0) return -1;

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    int reuse = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in saddr{};
    saddr.sin_family = AF_INET;
    saddr.sin_port = htons(std::stoul(argv[4]));
    saddr.sin_addr.s_addr = INADDR_ANY;
    bind(sock, (sockaddr*)&saddr, sizeof(saddr));

    ip_mreq mreq{};
    inet_pton(AF_INET, argv[3], &mreq.imr_multiaddr);
    inet_pton(AF_INET, argv[5], &mreq.imr_interface);
    setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));

    signal(SIGTERM, stopSignal);
    signal(SIGINT, stopSignal);

    auto inFmt = setupFormat(in);
    auto outFmt = setupFormat(out);
    uint32_t frameBytes = outFmt.fmt.pix_mp.plane_fmt[0].sizeimage;

    in.requestBuffers(4);
    out.requestBuffers(3);
    for (auto b : in.buffers()) in.queueBuffer(b);
    for (auto b : out.buffers()) {
        b->v4l2buf().field = (b->v4l2buf().index % 2) ? V4L2_FIELD_BOTTOM : V4L2_FIELD_TOP;
        b->v4l2buf().m.planes[0].bytesused = frameBytes;
        memset(b->data(0), 0x80, frameBytes);
        out.queueBuffer(b);
    }

    int inType = in.type(), outType = out.type();
    in.ioctl(VIDIOC_STREAMON, &inType);
    out.ioctl(VIDIOC_STREAMON, &outType);

    std::queue<V4L2Device::BufferPtr> inQ, outQ;
    pollfd pfd[2] = {{in.fd(), POLLIN, 0}, {out.fd(), POLLOUT, 0}};
    uint64_t frames = 0;

    while (!shouldStop) {
        poll(pfd, 2, 100);
        if (pfd[0].revents & POLLIN) inQ.push(in.dequeueBuffer());
        if (pfd[1].revents & POLLOUT) outQ.push(out.dequeueBuffer());

        while (!inQ.empty() && !outQ.empty()) {
            auto ib = inQ.front(); inQ.pop();
            if (inQ.size() >= 2) { in.queueBuffer(ib); continue; }
            auto ob = outQ.front(); outQ.pop();
            size_t sz = ib->bytesused(0) ? ib->bytesused(0) : frameBytes;
            if (sz > frameBytes) sz = frameBytes;
            memcpy(ob->data(0), ib->data(0), sz);
            ob->v4l2buf().field = ib->v4l2buf().field;
            ob->v4l2buf().m.planes[0].bytesused = sz;
            out.queueBuffer(ob);
            in.queueBuffer(ib);
            if (++frames % 50 == 0)
                std::cout << "RX received & played " << frames << " fields (" << sz << " bytes)\n";
        }
    }

    out.ioctl(VIDIOC_STREAMOFF, &outType);
    in.ioctl(VIDIOC_STREAMOFF, &inType);
    close(sock);
    return 0;
}
