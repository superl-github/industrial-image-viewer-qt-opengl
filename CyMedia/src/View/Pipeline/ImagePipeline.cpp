#include "ImagePipeline.h"

#include "ImageProcessor.h"
#include "../../common/CyMediaLog.h"
#include "../../Calculate/Calculate.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QWaitCondition>

#include <atomic>
#include <cstring>
#include <memory>

#define LOW_SPEED_DATA_FPS (2.1)

namespace CyMedia {
    namespace {
        uint8_t* allocAligned(size_t bytes) {
#ifdef _MSC_VER
            return static_cast<uint8_t*>(_aligned_malloc(bytes, 64));
#else
            return new uint8_t[bytes];
#endif
        }

        void freeAligned(uint8_t* p) {
            if (!p) return;
#ifdef _MSC_VER
            _aligned_free(p);
#else
            delete[] p;
#endif
        }

        /// 最近一帧原始数据：要么是内部拷贝（owned），要么是外部零拷贝帧（external）。
        struct RawFrame {
            std::shared_ptr<uint8_t[]> owned;
            std::shared_ptr<const FrameBuffer> external;
            ImageShowInfo info;

            const uint8_t* data() const {
                return external ? external->data : owned.get();
            }
            bool valid() const {
                return info.length > 0 && data() != nullptr;
            }
            void reset() {
                owned.reset();
                external.reset();
                info = ImageShowInfo();
            }
        };
    }

    class ImagePipeline::Impl {
    public:
        struct Slot {
            ImageShowInfo info;
            uint8_t* data = nullptr;
            /// 非空表示该槽位引用外部零拷贝帧，此时 data 不参与处理。
            std::shared_ptr<const FrameBuffer> external;
            uint64_t capacity = 0;
            bool isSource = false;
            bool copySource = true;
            bool updateDisplay = true;
            bool updateStretch = true;
            bool countFps = true;
            std::atomic<bool> ready{ false };

            Slot() = default;
            Slot(const Slot&) = delete;
            Slot& operator=(const Slot&) = delete;
            ~Slot() { freeAligned(data); }

            /// 本槽位实际要处理的数据（外部帧优先）。
            const uint8_t* payload() const { return external ? external->data : data; }

            void ensureCapacity(uint64_t need) {
                if (capacity >= need) return;
                freeAligned(data);
                data = allocAligned(need);
                capacity = data ? need : 0;
            }
        };

        /// 工作线程取出的不可变任务快照。
        struct WorkItem {
            ImageShowInfo info;
            uint8_t* data = nullptr;
            /// 零拷贝帧的持有者：保证 data 在处理期间有效。
            std::shared_ptr<const FrameBuffer> keepAlive;
            bool isSource = false;
            bool copySource = true;
            bool updateDisplay = true;
            bool updateStretch = true;
            bool countFps = true;
        };

    public:
        explicit Impl(Sink* s) : sink(s) {
            allocateSlots(kDefaultStack);
            fpsTimer.start();
        }

        ~Impl() { stop(); }

        bool submit(const ImageShowInfo& info, void* data, bool force) {
            return enqueue(info, data, nullptr, force);
        }

        bool submit(const ImageShowInfo& info, std::shared_ptr<const FrameBuffer> frame, bool force) {
            if (!frame || !frame->data || frame->length < info.length) {
                CyMediaLog::instance().log_printf_Error(
                    "[ImagePipeline] invalid zero-copy frame: %dx%d len=%llu buf=%p/%llu",
                    info.width, info.height, info.length,
                    frame ? static_cast<const void*>(frame->data) : nullptr,
                    frame ? frame->length : 0u);
                return false;
            }
            // 先取指针再移走 shared_ptr：两者作为同一调用的实参时求值顺序不确定，
            // 参数初始化可能先把 frame 移空，再求值 frame->data 就会解引用空指针。
            const uint8_t* bytes = frame->data;
            return enqueue(info, const_cast<uint8_t*>(bytes), std::move(frame), force);
        }

        /// 入队/直处理公共路径；keepAlive 非空表示零拷贝外部帧。
        bool enqueue(const ImageShowInfo& info, void* data,
            std::shared_ptr<const FrameBuffer> keepAlive, bool force) {
            if (!data || info.width <= 0 || info.height <= 0
                || info.bit <= 0 || info.bit > 32 || info.length <= 0) {
                CyMediaLog::instance().log_printf_Error(
                    "[ImagePipeline] invalid frame: w=%d h=%d bit=%d len=%llu data=%p",
                    info.width, info.height, int(info.bit), info.length, data);
                return false;
            }
            //static const int32_t kMaxImagePixelSize = 16384 * 16384;//通常显卡最大纹理尺寸
            //if (info.width * info.height > kMaxImagePixelSize) {
            //    CyMediaLog::instance().log_printf_Warning (
            //        "[ImagePipeline] frame too large: %d(%d %d), max %d",
            //        info.width * info.height, info.width, info.height, kMaxImagePixelSize);
            //    return false;
            //}

            const Options opt = options();
            if (directMode.load(std::memory_order_acquire)) {
                WorkItem item;
                item.info = info;
                item.data = static_cast<uint8_t*>(data);
                item.keepAlive = keepAlive;
                item.isSource = false;
                // 外部帧只需保住引用，不必再挑帧复制
                item.copySource = keepAlive
                    ? true
                    : (dataSlow.load() || (++copyCounter >= 10));
                if (copyCounter >= 10) copyCounter = 0;
                item.updateDisplay = true;
                item.updateStretch = true;
                item.countFps = true;
                process(item, directProcessor, opt);
                return true;
            }

            uint64_t droppedSnapshot = 0;
            uint64_t allocFailLen = 0;
            {
                QMutexLocker lock(&mutex);
                Slot* slot = acquireSlotLocked(force);
                if (!slot) {
                    droppedSnapshot = ++droppedFrames;
                }
                else {
                    slot->info = info;
                    slot->external = keepAlive;
                    if (keepAlive) {
                        // 零拷贝：槽位只持有 shared_ptr，不再 memcpy
                        slot->isSource = false;
                        slot->copySource = true;
                        slot->updateDisplay = true;
                        slot->updateStretch = true;
                        slot->countFps = true;
                        slot->ready.store(true, std::memory_order_release);
                    }
                    else {
                        // 深拷贝入队，upImageData 返回后调用方即可复用 data。
                        slot->ensureCapacity(info.length);
                        if (!slot->data) {
                            allocFailLen = info.length;
                            slot->ready.store(false, std::memory_order_release);
                        }
                        else {
                            std::memcpy(slot->data, data, info.length);
                            slot->isSource = false;
                            slot->copySource = dataSlow.load(std::memory_order_relaxed) || (++copyCounter >= 10);
                            if (copyCounter >= 10) copyCounter = 0;
                            slot->updateDisplay = true;
                            slot->updateStretch = true;
                            slot->countFps = true;
                            slot->ready.store(true, std::memory_order_release);
                        }
                    }
                }
            }
            if (allocFailLen) {
                CyMediaLog::instance().log_printf_Error(
                    "[ImagePipeline] allocate %llu bytes failed", allocFailLen);
                return false;
            }
            if (droppedSnapshot) {
                // 丢帧属于正常背压，首次与每 100 帧记录一次，避免刷屏。
                if (droppedSnapshot == 1 || (droppedSnapshot % 100) == 0) {
                    CyMediaLog::instance().log_printf_Warning(
                        "[ImagePipeline] frame queue full, dropped %llu frame(s) (stack=%u, force=0)",
                        static_cast<unsigned long long>(droppedSnapshot), stackSize);
                }
                return false;
            }

            ensureThread();
            cond.wakeOne();
            return true;
        }

        void requestReprocess(bool updateDisplay, bool updateStretch, bool force) {
            if (directMode.load(std::memory_order_acquire)) {
                if (sink) sink->onNeedImage();
                if (!haveImage.load(std::memory_order_acquire)) {
                    CyMediaLog::instance().log_printf_Debug(
                        "[ImagePipeline] reprocess skipped: no image (direct mode)");
                    return;
                }

                WorkItem item;
                {
                    QMutexLocker lock(&mutex);
                    if (!raw.valid()) {
                        CyMediaLog::instance().log_printf_Warning(
                            "[ImagePipeline] reprocess failed: raw frame missing (direct mode)");
                        return;
                    }
                    item.info = raw.info;
                    item.data = const_cast<uint8_t*>(raw.data());
                    item.keepAlive = raw.external;
                }
                item.isSource = true;
                item.copySource = false;
                item.updateDisplay = updateDisplay;
                item.updateStretch = updateStretch;
                item.countFps = false;
                process(item, directProcessor, options());
                return;
            }

            if (!haveImage.load(std::memory_order_acquire)) {
                CyMediaLog::instance().log_printf_Debug(
                    "[ImagePipeline] reprocess skipped: no image");
                return;
            }

            {
                QMutexLocker lock(&mutex);
                Slot* slot = acquireSlotLocked(force);
                if (!slot) {
                    CyMediaLog::instance().log_printf_Debug(
                        "[ImagePipeline] reprocess dropped: frame queue full (stack=%u)", stackSize);
                    return;
                }
                slot->isSource = true;
                slot->copySource = false;
                slot->updateDisplay = updateDisplay;
                slot->updateStretch = updateStretch;
                slot->countFps = false;
                slot->ready.store(true, std::memory_order_release);
            }

            ensureThread();
            cond.wakeOne();
        }

        void clear() {
            CyMediaLog::instance().log_printf_Info(
                "[ImagePipeline] clear (stack=%u, haveImage=%d)",
                stackSize, int(haveImage.load(std::memory_order_acquire)));
            stopThread();
            {
                QMutexLocker lock(&mutex);
                for (uint32_t i = 0; i < stackSize; ++i) {
                    frameSlots[i].ready.store(false, std::memory_order_release);
                }
                currentSlot.store(-1, std::memory_order_release);
                writeSlot.store(0, std::memory_order_relaxed);
                raw.reset();
                imageInfo = ImageShowInfo();
                droppedFrames = 0;
            }
            haveImage.store(false, std::memory_order_release);
            fpsCount = 0;
            fpsTimer.restart();
            fpsLogged = false;
            cond.wakeAll();
        }

        void stop() {
            stopThread();
        }

        void setStackSize(uint32_t num) {
            num = num < 1 ? 1 : (num > 10 ? 10 : num);
            if (num == stackSize) return;

            const uint32_t old = stackSize;
            const bool wasRunning = thread && thread->isRunning();
            CyMediaLog::instance().log_printf_Info(
                "[ImagePipeline] stack size: %u -> %u (restart=%d)",
                old, num, int(wasRunning));
            stopThread();
            {
                QMutexLocker lock(&mutex);
                allocateSlots(num);
            }
            if (wasRunning) {
                ensureThread();
            }
        }

        void setDirect(bool direct) {
            if (directMode.load(std::memory_order_acquire) == direct) return;

            CyMediaLog::instance().log_printf_Info(
                "[ImagePipeline] direct mode %s", direct ? "enabled" : "disabled");
            stopThread();
            directMode.store(direct, std::memory_order_release);
            {
                QMutexLocker lock(&mutex);
                for (uint32_t i = 0; i < stackSize; ++i) {
                    frameSlots[i].ready.store(false, std::memory_order_release);
                }
                currentSlot.store(-1, std::memory_order_release);
                writeSlot.store(0, std::memory_order_relaxed);
            }
            if (direct) {
                fpsTimer.restart();
                fpsCount = 0;
            }
        }

        void setOptions(const Options& opt) {
            QMutexLocker lock(&mutex);
            optionsValue = opt;
        }

        Options options() const {
            QMutexLocker lock(&mutex);
            return optionsValue;
        }

        void setImageCallback(ImageFrameCallback cb, void* user) {
            QMutexLocker lock(&mutex);
            imageCallback = std::move(cb);
            imageCallbackUser = user;
        }

        bool samplePixel(int x, int y, double* r, double* g, double* b, bool* gray) {
            QMutexLocker lock(&mutex);
            if (!raw.valid()) return false;
            if (x < 0 || y < 0 || x >= raw.info.width || y >= raw.info.height) return false;

            ImageShowInfo info = raw.info;
            ImageColorOpe ope;
            ope.bayerFunc = optionsValue.demosaic;
            ope.YUVFunc = optionsValue.yuv;
            ope.stretchType = optionsValue.stretch;
            ope.stretch_S = optionsValue.stretchRange.start;
            ope.stretch_E = optionsValue.stretchRange.end;

            double rr = 0.0, gg = 0.0, bb = 0.0;
            CyMediaCalc::calcCoordinateColor(info, const_cast<uint8_t*>(raw.data()), x, y, &rr, &gg, &bb, ope);
            if (r) *r = rr;
            if (g) *g = gg;
            if (b) *b = bb;
            if (gray) {
                *gray = info.isMono()
                    || (info.isBayer() && ope.bayerFunc == DEMOSAIC_NONE)
                    || (info.isYUV() && ope.YUVFunc == YUVTRANS_Y);
            }
            return true;
        }

        //==================== 线程 ====================
        void ensureThread() {
            if (!thread) {
                thread = QThread::create([this]() { run(); });
                running.store(true, std::memory_order_release);
                thread->start();
                CyMediaLog::instance().log_printf_Debug(
                    "[ImagePipeline] worker thread started");
                return;
            }
            if (!thread->isRunning()) {
                running.store(true, std::memory_order_release);
                thread->start();
                CyMediaLog::instance().log_printf_Debug(
                    "[ImagePipeline] worker thread restarted");
            }
        }

        void stopThread() {
            const bool hadThread = (thread != nullptr);
            running.store(false, std::memory_order_release);
            cond.wakeAll();
            if (thread) {
                thread->quit();
                thread->wait();
                delete thread;
                thread = nullptr;
            }
            if (hadThread) {
                CyMediaLog::instance().log_printf_Debug(
                    "[ImagePipeline] worker thread stopped");
            }
        }

        void run() {
            CyMediaLog::instance().log_printf_Debug(
                "[ImagePipeline] worker thread running");
            while (running.load(std::memory_order_acquire)) {
                // 等待渲染端（OpenGL）就绪。渲染端未初始化时帧会持续积压，
                // 因此每 30s 记录一次等待状态，便于定位"只入队不上屏"的问题。
                QElapsedTimer readyWait;
                readyWait.start();
                qint64 lastWarnMs = 0;
                while (running.load(std::memory_order_acquire) && sink && !sink->isReady()) {
                    const qint64 elapsed = readyWait.elapsed();
                    if (elapsed - lastWarnMs >= 30000) {
                        lastWarnMs = elapsed;
                        CyMediaLog::instance().log_printf_Warning(
                            "[ImagePipeline] renderer not ready, frames are queued (%lld ms)",
                            elapsed);
                    }
                    QThread::msleep(1);
                }
                if (!running.load(std::memory_order_acquire)) break;

                int idx = -1;
                WorkItem item;
                Options opt;
                bool idleTick = false;
                {
                    QMutexLocker lock(&mutex);
                    while (running.load(std::memory_order_acquire) && idx < 0) {
                        for (uint32_t i = 0; i < stackSize; ++i) {
                            if (frameSlots[i].ready.load(std::memory_order_acquire)) {
                                idx = int(i);
                                currentSlot.store(idx, std::memory_order_release);
                                break;
                            }
                        }
                        if (idx >= 0) break;
                        // 没有待处理帧：限时等待而不是无限等待。超时说明一段时间没有新数据
                        //（停止采集、数据源断开等），这时也要结算一次帧率，否则
                        // dataFps / dataSlow 会永远停在上一次的值——统计不应依赖外部给帧。
                        if (false == cond.wait(&mutex, kIdleFpsTickMs)) {
                            idleTick = true;
                            break;
                        }
                    }

                    if (idx >= 0) {
                        Slot& slot = frameSlots[idx];
                        item.info = slot.info;
                        item.data = const_cast<uint8_t*>(slot.payload());
                        item.keepAlive = slot.external;
                        item.isSource = slot.isSource;
                        item.copySource = slot.copySource;
                        item.updateDisplay = slot.updateDisplay;
                        item.updateStretch = slot.updateStretch;
                        item.countFps = slot.countFps;
                        opt = optionsValue;
                        if (item.isSource) {
                            if (!raw.valid()) {
                                CyMediaLog::instance().log_printf_Warning(
                                    "[ImagePipeline] reprocess skipped: raw frame unavailable");
                                slot.ready.store(false, std::memory_order_release);
                                currentSlot.store(-1, std::memory_order_release);
                                continue;
                            }
                            item.info = raw.info;
                            item.data = const_cast<uint8_t*>(raw.data());
                            item.keepAlive = raw.external;
                        }
                    }
                }

                if (idx < 0) {
                    if (idleTick) updateFps(false, true);
                    continue;
                }

                process(item, workerProcessor, opt);

                {
                    QMutexLocker lock(&mutex);
                    frameSlots[idx].ready.store(false, std::memory_order_release);
                    // 释放零拷贝帧对调用方缓冲的引用
                    frameSlots[idx].external.reset();
                    currentSlot.store(-1, std::memory_order_release);
                }
            }
            CyMediaLog::instance().log_printf_Debug(
                "[ImagePipeline] worker thread exited");
        }

        //==================== 处理 ====================
        void process(const WorkItem& item, ImageProcessor& processor, const Options& opt) {
            if (!item.data) {
                CyMediaLog::instance().log_printf_Error(
                    "[ImagePipeline] process skipped: null frame data");
                return;
            }
            updateFps(item.countFps);

            ImageShowInfo info = item.info;
            void* data = item.data;

            // 保存一份原始帧，供像素采样/参数变化后的重处理。
            // 零拷贝帧只要 retain 引用，不必再复制整帧。
            if (!item.isSource) {
                if (item.keepAlive) {
                    retainRawFrame(info, item.keepAlive);
                }
                else if (item.copySource) {
                    copyRawFrame(info, static_cast<const uint8_t*>(data));
                }
            }

            ImageProcessor::Context ctx;
            ctx.colorOpe.bayerFunc = opt.demosaic;
            ctx.colorOpe.YUVFunc = opt.yuv;
            ctx.colorOpe.stretchType = opt.stretch;
            ctx.colorOpe.stretch_S = opt.stretchRange.start;
            ctx.colorOpe.stretch_E = opt.stretchRange.end;
            ctx.bayerToRgbOnCpu = opt.forceCpuBayer || opt.demosaic == DEMOSAIC_AHD;
            ctx.yuvToRgbOnCpu = opt.forceCpuYuv;

            if (!processor.process(info, data, ctx)) {
                CyMediaLog::instance().log_printf_Error(
                    "[ImagePipeline] format conversion failed: %dx%d bit=%d format=%d len=%llu",
                    info.width, info.height, int(info.bit), int(info.format), info.length);
                return;
            }

            haveImage.store(true, std::memory_order_release);
            {
                QMutexLocker lock(&mutex);
                imageInfo = info;
            }

            if (sink) {
                PipelineFrame frame;
                frame.info = info;
                frame.data = static_cast<uint8_t*>(data);
                frame.colorOpe = ctx.colorOpe;
                frame.isSource = item.isSource;
                frame.updateDisplay = item.updateDisplay && !item.isSource;
                frame.updateStretch = item.updateStretch;
                frame.stretchPanelVisible = opt.stretchPanelVisible;
                frame.stretch = opt.stretchRange;
                sink->onFrame(frame);
            }

            if (!item.isSource) {
                ImageFrameCallback cb;
                void* user = nullptr;
                {
                    QMutexLocker lock(&mutex);
                    cb = imageCallback;
                    user = imageCallbackUser;
                }
                if (cb) {
                    cb(info, static_cast<uint8_t*>(data), user);
                }
            }
        }

        void copyRawFrame(const ImageShowInfo& info, const uint8_t* data) {
            if (false == enableCopyRawData.load()) return;
            QMutexLocker lock(&mutex);
            raw.external.reset();
            if (!raw.owned || raw.info.length != info.length) {
                raw.owned.reset(new uint8_t[info.length]);
            }
            std::memcpy(raw.owned.get(), data, info.length);
            raw.info = info;
        }

        /// 零拷贝帧：只保留 shared_ptr，不复制数据。
        void retainRawFrame(const ImageShowInfo& info, const std::shared_ptr<const FrameBuffer>& frame) {
            if (false == enableCopyRawData.load() || !frame) return;
            QMutexLocker lock(&mutex);
            raw.owned.reset();
            raw.external = frame;
            raw.info = info;
        }

        // idle = true：没有新帧时的定时结算（由 run() 的空闲等待超时触发）
        void updateFps(bool count, bool idle = false) {
            if (count) ++fpsCount;

            if (!fpsTimer.isValid()) fpsTimer.start();
            const qint64 elapsed = fpsTimer.elapsed();
            if (elapsed <= 0) return;

            const bool direct = directMode.load(std::memory_order_acquire);
            // 有帧时沿用原阈值（够 30 帧或 3s）；空闲时每 1s 结算一次，
            // 这样停采后 dataFps 会衰减到 0、dataSlow 回到 true
            const bool enough = idle
                ? (elapsed >= kIdleFpsWindowMs)
                : (direct ? (elapsed >= 1000) : (fpsCount >= 30 || elapsed >= 3000));
            if (!enough) return;

            const double fps = 1000.0 * double(fpsCount) / double(elapsed);
            dataFps.store(fps, std::memory_order_release);
            const bool slow = fps < LOW_SPEED_DATA_FPS;
            const bool wasSlow = dataSlow.exchange(slow, std::memory_order_acq_rel);
            if (!fpsLogged || wasSlow != slow) {
                fpsLogged = true;
                CyMediaLog::instance().log_printf_Info(
                    "[ImagePipeline] data rate %s: %.2f fps (threshold %.1f)",
                    slow ? "slow" : "normal", fps, LOW_SPEED_DATA_FPS);
            }
            fpsCount = 0;
            fpsTimer.restart();
        }

        //==================== 队列 ====================
        /// 仅在持有 mutex 时调用。
        Slot* acquireSlotLocked(bool force) {
            uint32_t slot = writeSlot.load(std::memory_order_relaxed) % stackSize;
            for (uint32_t tries = 0; tries < stackSize; ++tries) {
                if (int(slot) != currentSlot.load(std::memory_order_acquire)
                    && !frameSlots[slot].ready.load(std::memory_order_acquire)) {
                    writeSlot.store((slot + 1) % stackSize, std::memory_order_relaxed);
                    frameSlots[slot].ready.store(false, std::memory_order_release);
                    return &frameSlots[slot];
                }
                slot = (slot + 1) % stackSize;
            }
            if (!force) return nullptr;

            slot = uint32_t((currentSlot.load(std::memory_order_acquire) + 1) % int(stackSize));
            frameSlots[slot].ready.store(false, std::memory_order_release);
            return &frameSlots[slot];
        }

        void allocateSlots(uint32_t num) {
            stackSize = num;
            frameSlots.reset(new Slot[num]);
            currentSlot.store(-1, std::memory_order_release);
            writeSlot.store(0, std::memory_order_relaxed);
        }

    public:
        static const uint32_t kDefaultStack = 3;
        /// 空闲帧率结算周期：没有新帧时也按它推进 dataFps / dataSlow（统计不依赖外部给帧）
        static const int kIdleFpsTickMs = 250;
        /// 空闲结算的统计窗口：停采后约 1s 内 dataFps 归零、dataSlow 回到 true
        static const qint64 kIdleFpsWindowMs = 1000;

        Sink* sink = nullptr;
        mutable QMutex mutex;
        QWaitCondition cond;

        QThread* thread = nullptr;
        std::atomic<bool> running{ false };
        std::atomic<bool> directMode{ false };
        std::atomic<bool> haveImage{ false };
        std::atomic<bool> dataSlow{ true };
        std::atomic<double> dataFps{ 0.0 };
        std::atomic<uint32_t> writeSlot{ 0 };
        std::atomic<int> currentSlot{ -1 };

        std::unique_ptr<Slot[]> frameSlots;
        uint32_t stackSize = kDefaultStack;

        ImageShowInfo imageInfo;
        std::atomic<bool> enableCopyRawData{ true };
        RawFrame raw;

        Options optionsValue;
        ImageFrameCallback imageCallback;
        void* imageCallbackUser = nullptr;

        ImageProcessor workerProcessor;
        ImageProcessor directProcessor;

        QElapsedTimer fpsTimer;
        int64_t fpsCount = 0;
        bool fpsLogged = false;
        int copyCounter = 0;
        uint64_t droppedFrames = 0;
    };

    ImagePipeline::ImagePipeline(Sink* sink)
        : d(new Impl(sink)) {
    }

    ImagePipeline::~ImagePipeline() {
        delete d;
        d = nullptr;
    }

    bool ImagePipeline::submit(const ImageShowInfo& info, void* data, bool force) {
        return d->submit(info, data, force);
    }

    bool ImagePipeline::submit(const ImageShowInfo& info,
        std::shared_ptr<const FrameBuffer> frame, bool force) {
        return d->submit(info, std::move(frame), force);
    }

    void ImagePipeline::setStackSize(uint32_t num) {
        d->setStackSize(num);
    }

    uint32_t ImagePipeline::stackSize() const {
        return d->stackSize;
    }

    void ImagePipeline::setDirect(bool direct) {
        d->setDirect(direct);
    }

    bool ImagePipeline::direct() const {
        return d->directMode.load(std::memory_order_acquire);
    }

    void ImagePipeline::requestReprocess(bool updateDisplay, bool updateStretch, bool force) {
        d->requestReprocess(updateDisplay, updateStretch, force);
    }

    void ImagePipeline::clear() {
        d->clear();
    }


    bool ImagePipeline::isRunning() const {
        return d->running.load(std::memory_order_acquire);
    }

    bool ImagePipeline::hasImage() const {
        return d->haveImage.load(std::memory_order_acquire);
    }

    ImageShowInfo ImagePipeline::imageInfo() const {
        QMutexLocker lock(&d->mutex);
        return d->imageInfo;
    }


    void ImagePipeline::setFrameCache(bool enable) {
        d->enableCopyRawData.store(enable);
        if (false == enable) {
            ;//马上释放缓存内存？
        }
    }


    bool ImagePipeline::isFrameCacheEnabled() {
        return d->enableCopyRawData.load();
    }

    const uint8_t* ImagePipeline::latestCachedImage(CyMedia::ImageShowInfo& cacheInfo) {
        //等待队列中无数据？

        //返回
        if (!d->raw.valid()) return nullptr;
        cacheInfo = d->raw.info;
        return d->raw.data();
    }

    double ImagePipeline::dataFps() const {
        return d->dataFps.load(std::memory_order_acquire);
    }

    bool ImagePipeline::isDataSlow() const {
        return d->dataSlow.load(std::memory_order_acquire);
    }

    bool ImagePipeline::samplePixel(int x, int y, double* r, double* g, double* b, bool* gray) {
        return d->samplePixel(x, y, r, g, b, gray);
    }

    void ImagePipeline::setOptions(const Options& opt) {
        d->setOptions(opt);
    }

    ImagePipeline::Options ImagePipeline::options() const {
        return d->options();
    }

    void ImagePipeline::setImageCallback(ImageFrameCallback cb, void* user) {
        d->setImageCallback(std::move(cb), user);
    }

    void ImagePipeline::stop() {
        d->stop();
    }
}

