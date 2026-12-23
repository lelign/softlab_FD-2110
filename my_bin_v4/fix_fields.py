for fname in ["sdi-to-2110.cpp", "2110-to-sdi.cpp"]:
    with open(fname) as f:
        code = f.read()
    code = code.replace("V4L2_FIELD_INTERLACED", "V4L2_FIELD_ALTERNATE")
    old_preroll = "for (auto b : out.buffers()) {"
    new_preroll = """for (auto b : out.buffers()) {
        b->v4l2buf().field = (b->v4l2buf().index % 2) ? V4L2_FIELD_BOTTOM : V4L2_FIELD_TOP;"""
    code = code.replace(old_preroll, new_preroll)
    old_loop = "std::queue<V4L2Device::BufferPtr> inQ, outQ;"
    new_loop = "std::queue<V4L2Device::BufferPtr> inQ, outQ; v4l2_field expectedField = V4L2_FIELD_TOP;"
    code = code.replace(old_loop, new_loop)
    old_copy = """        if (!inQ.empty() && !outQ.empty()) {
            auto ob = outQ.front(); outQ.pop();
            auto ib = inQ.front(); inQ.pop();"""
    new_copy = """        while (!inQ.empty() && inQ.front()->v4l2buf().field != expectedField) {
            in.queueBuffer(inQ.front()); inQ.pop();
        }
        if (!inQ.empty() && !outQ.empty()) {
            auto ob = outQ.front(); outQ.pop();
            auto ib = inQ.front(); inQ.pop();
            expectedField = (expectedField == V4L2_FIELD_TOP) ? V4L2_FIELD_BOTTOM : V4L2_FIELD_TOP;"""
    code = code.replace(old_copy, new_copy)
    with open(fname, "w") as f:
        f.write(code)
