#include "CyMediaDisViewBckDraw.h"
#include "CyMediaDisView.h"
#include "Calculate.h"
#include "common/CyMediaLog.h"

#include <QApplication>
#include <QThread>
#include <QElapsedTimer>

// glGetError 会 flush 命令队列，每帧调用多次是实打实的开销（4K 上传时尤其明显）。
// Release 下把调用编译掉；需要诊断时在工程里定义 CYMEDIA_GL_DEBUG 重新打开。
#if defined(CYMEDIA_GL_DEBUG)
#  define CYMEDIA_GL_GET_ERROR(f) ((f)->glGetError())
#else
#  define CYMEDIA_GL_GET_ERROR(f) (GL_NO_ERROR)
#endif

CyMediaDisViewBckDraw::CyMediaDisViewBckDraw(QGraphicsView* view)
    : QObject(nullptr)
    , m_glslPathPrefixStr(":/resources/glslSource/") {
    m_view = view;
    // 初始化消息框
    m_message_glslError = new QMessageBox(
        QMessageBox::Warning,
        QString(""),
        QString(""),
        QMessageBox::Ok
    ); 
    m_message_overSize = new QMessageBox{
        QMessageBox::Warning,
        QString("texture error"),
        QString(""),
        QMessageBox::Ok
    };
    connect(this, &CyMediaDisViewBckDraw::textureSizeOver, this, [this](bool flag, QString txt) {
        if (flag) {
            showOverSizeError(txt);
        }
        else {
            hideOverSizeError();
        }
        });
    // 初始化默认值
    oneTexturePara* pTex = nullptr;
    for (int i = 0; i < 2; i++) {
        pTex = &m_textureInfo[i];
        pTex->showInfo.width = 1000;
        pTex->showInfo.height = 1000;
        pTex->showInfo.bit = 8;
        pTex->showInfo.special_pixel = CyMedia::PIXEL_VALUE_INT;
        pTex->showInfo.format = CyMedia::MONO;
        pTex->showInfo.upLenth();
        updateTextureFormat(pTex->showInfo, i);
    }
    m_vertex_current_w = pTex->showInfo.width;
    m_vertex_current_h = pTex->showInfo.height;

    // 初始化颜色映射
    initColorMap(colorMapPath());

    // 设置 FPS 计时器
    DisFpsTimer = new QTimer(this);
    DisFpsTimer->setTimerType(Qt::PreciseTimer);
    connect(DisFpsTimer, &QTimer::timeout, this, [this]() {
        if (DisFpsETimer.isValid()) {
            DisFps = (showFpsCount * 1000.0) / DisFpsETimer.elapsed();
            TextureFps = (texrureFpsCount * 1000.0) / DisFpsETimer.elapsed();
            texrureFpsCount = showFpsCount = 0;
            DisFpsETimer.restart();
        }
        else {
            DisFpsETimer.start();
        }
        });
    DisFpsTimer->start(1000);
    CyMediaLog::instance().log_printf_Debug(
        "[Render] backend created (view=%p)", (void*)view);
}

CyMediaDisViewBckDraw::~CyMediaDisViewBckDraw() {
    clearGL();
    delete[] m_ColorMapData;
    m_ColorMapData = nullptr;
    CyMediaLog::instance().log_printf_Debug(
        "[Render] backend destroyed");
}

void CyMediaDisViewBckDraw::renderTexture(QOpenGLExtraFunctions* f, QOpenGLVertexArrayObject* VAO, const QRectF& targetRect, int viewWidth, int viewHeight, const QTransform& transform /*= QTransform()*/) {
    if (!m_gl_init || !m_haveImage.load() || !f || !VAO) return;
    f->initializeOpenGLFunctions();

    GLenum err;
    // 获取当前前台纹理索引
    int idx = m_texture_front_Index.load();
    oneTexturePara* pTex = &m_textureInfo[idx];
    
    if (!m_shader_program) {
        return;
    }

    pTex->isReBiuld = false;
    if (!recompileShader(f, pTex)) {
        return;
    }
    // 绑定主纹理（主纹理、U/V、ColorMap）
    f->glActiveTexture(GL_TEXTURE0); f->glBindTexture(GL_TEXTURE_2D, pTex->glTexture->textureId());
    err = CYMEDIA_GL_GET_ERROR(f);
    if (err) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] bind main texture failed, glErr=0x%04X", unsigned(err));
    }
    //U 纹理
    if (pTex->useUTex) {
        f->glActiveTexture(GL_TEXTURE1);
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureU->textureId());
    }
    //V纹理
    if (pTex->useVTex) {
        f->glActiveTexture(GL_TEXTURE2);
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureV->textureId());
    }
    //ColorMap纹理
    f->glActiveTexture(GL_TEXTURE3);
    f->glBindTexture(GL_TEXTURE_2D, pTexture_ColorMap->textureId());

    // 更新顶点（如果图像尺寸变化）
    if (pTex->showInfo.width != m_vertex_current_w ||
        pTex->showInfo.height != m_vertex_current_h ||
        pTex->packTexWidth != m_vertex_current_w_packed ||
        pTex->packTexHeight != m_vertex_current_h_packed) {
        upVertex(f, pTex->showInfo.width, pTex->showInfo.height,
            pTex->packTexWidth, pTex->packTexHeight);
    }

    // 绑定着色器
    f->glUseProgram(m_shader_program->programId());
    f->glViewport(0, 0, viewWidth, viewHeight);

    //设置纹理采样器
    upShaderUniformSampler(f);
    //更新着色器参数
    if (pTex->needUpImageInfo || pTex->isReBiuld) {
        upShaderUniformImageInfo(f, idx, int(pTex->glslNcolor));
        pTex->needUpImageInfo = false;
    }

    // 构建投影矩阵：使用传入的视口尺寸，并结合 transform
    QMatrix4x4 proj;
    proj.setToIdentity();
    proj.ortho(0.0f, viewWidth, viewHeight, 0.0f, -1000.0f, 1000.0f);
    QMatrix4x4 finalMat = proj * transform;
    upShaderUniformOther(f, finalMat);

    //绘制
    QOpenGLVertexArrayObject::Binder vaobinder(VAO);
    err = CYMEDIA_GL_GET_ERROR(f);
    if (err != GL_NO_ERROR) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] stale GL error before draw, glErr=0x%04X", unsigned(err));
    }
    f->glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, 0);
    err = CYMEDIA_GL_GET_ERROR(f);
    if (err != GL_NO_ERROR) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] draw failed, glErr=0x%04X", unsigned(err));
    }

    // 解绑
    f->glBindTexture(GL_TEXTURE_2D, 0);
    m_shader_program->release();
    vaobinder.release();
}

void CyMediaDisViewBckDraw::initgl(QOpenGLContext* ctx) {
    QMutexLocker locker(&m_glMutex);
    if (m_gl_init) return;
    if (!ctx) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] initgl failed: null OpenGL context");
        return;
    }
    QOpenGLExtraFunctions* f = ctx->extraFunctions();
    if (!f) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] initgl failed: extraFunctions() is null");
        return;
    }
    f->initializeOpenGLFunctions();
    if (false == initglsl(f)) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] initgl failed: shader initialization failed");
        return;
    }
    initVertex(f, m_textureInfo[0].showInfo);
    if (!pVAO || !pVBO || !pEBO
        || !pVAO->isCreated() || !pVBO->isCreated() || !pEBO->isCreated()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] initgl failed: vertex buffers are not ready");
        return;
    }
    f->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);//使用原因参考CyMediaDisViewBckDraw::upBackGround内“upTexture”处
    initTexture(f);
    f->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    // Surface
    m_offscreenSurface = new QOffscreenSurface();
    m_offscreenSurface->setFormat(ctx->format());
    m_offscreenSurface->create();
    if (!m_offscreenSurface->isValid()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] offscreen surface is invalid after creation");
        m_gl_init = false;
        delete m_offscreenSurface;
        m_offscreenSurface = nullptr;
        return;
    }

    // 获取最大纹理尺寸
    f->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &m_gl_texture_max_size);

    //禁用驱动优化
    f->glDisable(GL_TEXTURE_RECTANGLE);
    f->glHint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST);

    m_ctx_main = ctx;
    m_gl_init = true;
    const QSurfaceFormat fmt = ctx->format();
    CyMediaLog::instance().log_printf_Info(
        "[Render] OpenGL initialized: %d.%d %s, max texture %d",
        fmt.majorVersion(), fmt.minorVersion(),
        fmt.profile() == QSurfaceFormat::CoreProfile ? "core" : "compatibility",
        m_gl_texture_max_size);
}

bool CyMediaDisViewBckDraw::glIsInit() {
    return m_gl_init;
}

void CyMediaDisViewBckDraw::drawBackground(QPainter* painter, const QRectF& rect) {
    QMutexLocker locker(&m_glMutex);
    GLenum err;
    QSize viewRect = m_view->viewport()->size() * m_view->viewport()->devicePixelRatioF();
    if (false == m_haveImage) {
        painter->save();
        //painter->resetTransform();
        int baseSize = qMin(viewRect.width(), viewRect.height()) / 10;
        int fontSize = qBound(16, baseSize, 48);

        QFont font("Microsoft YaHei", fontSize);
        painter->setFont(font);
        painter->setPen(QColor(200, 200, 200));
        painter->drawText(rect, Qt::AlignCenter, tr("No Image"));
        painter->restore();
        return;
    }

    showFpsCount++;
    if (false == m_gl_init) return;

    // 先允许上传线程投递下一次刷新，再取待呈现索引：
    // 若顺序反过来，"取完索引之后才到达的新帧"可能既被消费掉、又没有新的 update 事件，
    // 画面会停在上一帧（停流时表现为最后一帧不显示）。
    m_updatePosted.store(false);
    const int pending = m_pendingIndex.exchange(-1);
    if (pending >= 0) {
        // 只切到"已经写完"的纹理；正在写入的那块由上传线程通过 m_glMutex 与这里互斥
        m_texture_front_Index.store(pending);
    }
    const int idx = m_texture_front_Index.load();
    oneTexturePara* pTex = &m_textureInfo[idx];

    //开始渲染
    painter->beginNativePainting();
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    if (!ctx) {
        CyMediaLog::instance().log_printf_Debug(
            "[Render] draw skipped: no current OpenGL context");
        painter->endNativePainting();
        return;
    }
    QOpenGLExtraFunctions* f = ctx->extraFunctions();
    if (!f) {
        CyMediaLog::instance().log_printf_Debug(
            "[Render] draw skipped: extraFunctions() is null");
        painter->endNativePainting();
        return;
    }

    //检查是否需要重新编译
    pTex->isReBiuld = false;
    if (false == recompileShader(f, pTex)) {
        //结束渲染
        painter->endNativePainting();
        return;
    }
    f->glClearColor(0.0, 0.0, 0.0, 0.0);
    f->glClear(GL_COLOR_BUFFER_BIT);

    //主纹理
    f->glActiveTexture(GL_TEXTURE0);
    f->glBindTexture(GL_TEXTURE_2D, pTex->glTexture->textureId());
    //U 纹理
    if (pTex->useUTex) {
        f->glActiveTexture(GL_TEXTURE1);
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureU->textureId());
    }
    //V 纹理
    if (pTex->useVTex) {
        f->glActiveTexture(GL_TEXTURE2);
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureV->textureId());
    }
    //Colormap 纹理
    f->glActiveTexture(GL_TEXTURE3);
    f->glBindTexture(GL_TEXTURE_2D, pTexture_ColorMap->textureId());
    if (bColorMapChange) {
        f->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
            m_ColorMapData_Width,
            m_ColorMapData_Height,
            GL_RGBA, GL_UNSIGNED_BYTE, m_ColorMapData);
        GLenum glerr = CYMEDIA_GL_GET_ERROR(f);
        if (glerr != GL_NO_ERROR) {
            CyMediaLog::instance().log_printf_Warning(
                "[Render] glTexSubImage2D(colormap) failed: glErr=0x%04X, %dx%d",
                unsigned(glerr), m_ColorMapData_Width, m_ColorMapData_Height);
        }
        f->glFinish();
        bColorMapChange = false;
    }

    //更新顶点
    if (pTex->showInfo.width != m_vertex_current_w || 
        pTex->showInfo.height != m_vertex_current_h ||
        pTex->packTexWidth != m_vertex_current_w_packed ||
        pTex->packTexHeight != m_vertex_current_h_packed) {
        upVertex(f, pTex->showInfo.width, pTex->showInfo.height, pTex->packTexWidth, pTex->packTexHeight);
    }

    //绑定着色器程序
    f->glUseProgram(m_shader_program->programId());

    //更新着色器参数
    if (pTex->needUpImageInfo || pTex->isReBiuld) {
        upShaderUniformImageInfo(f, idx, int(pTex->glslNcolor));
        pTex->needUpImageInfo = false;
    }
    if (upStretchValue || pTex->isReBiuld) {
        updateStretchUniforms(f);
        upStretchValue = false;
    }
    if (viewRect.width() != m_projectionMat_Width ||
        viewRect.height() != m_projectionMat_Height) {
        m_projectionMat_Width = viewRect.width();
        m_projectionMat_Height = viewRect.height();
        m_projectionMat.setToIdentity();
        m_projectionMat.ortho(0.0f, m_projectionMat_Width, m_projectionMat_Height, 0.0f, -1000.0f, 1000.0f);
    }
    upShaderUniformOther(f, m_projectionMat * painter->worldTransform(), qobject_cast<CyMediaDisView*>(m_view)->zoomValue());
    
    // 绘制
    QOpenGLVertexArrayObject::Binder vaobinder(pVAO);
    f->glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, 0);

    // 解绑
    f->glBindTexture(GL_TEXTURE_2D, 0);
    m_shader_program->release();
    vaobinder.release();

    //结束渲染
    painter->endNativePainting();
}

QOpenGLContext* CyMediaDisViewBckDraw::createSharedContext() {
    QMutexLocker locker(&m_glMutex);
    if (!m_gl_init) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] create shared context skipped: renderer is not initialized");
        return nullptr;
    }

    QOpenGLContext* ctx = new QOpenGLContext;
    ctx->setFormat(m_ctx_main->format());   // 沿用主上下文的格式，确保兼容
    ctx->setShareContext(QOpenGLContext::globalShareContext());
    if (!ctx->create()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] shared context creation failed");
        delete ctx;
        return nullptr;
    }
    // 初始化离屏表面（但无需 makeCurrent 即可使用，为了安全仍做一次）
    if (!ctx->makeCurrent(m_offscreenSurface)) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] shared context makeCurrent failed");
        delete ctx;
        return nullptr;
    }
    ctx->doneCurrent();  // 释放，供外部线程使用
    CyMediaLog::instance().log_printf_Debug(
        "[Render] shared context created: %p (thread=%p)",
        (void*)ctx, (void*)QThread::currentThreadId());
    return ctx;
}

QOpenGLVertexArrayObject* CyMediaDisViewBckDraw::createVAO() {
    if (!pVBO || !pEBO || !m_shader_program) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] createVAO failed: VBO=%p EBO=%p program=%p",
            (void*)pVBO, (void*)pEBO, (void*)m_shader_program);
        return nullptr;
    }
    QOpenGLVertexArrayObject* tVAO = new QOpenGLVertexArrayObject();
    QOpenGLVertexArrayObject::Binder vaobinder(tVAO);
    pVBO->bind();
    pEBO->bind();
    m_shader_program->enableAttributeArray(0);
    m_shader_program->setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(VerticesAndTextureCoord));
    m_shader_program->enableAttributeArray(1);
    m_shader_program->setAttributeBuffer(1, GL_FLOAT, sizeof(QVector3D), 2, sizeof(VerticesAndTextureCoord));
    vaobinder.release();
    return tVAO;
}

void CyMediaDisViewBckDraw::initColorMap(QString path) {
    //初始化ColorMap内存
    //上传给着色器的是打包后的 256x1 RGBA 纹理，文件本身仍是三个 256 字节通道平面。
    m_ColorMapData = new quint8[(m_ColorMapFileSize / 3) * 4]();
    //添加默认
    m_ColorMapList.clear();
    m_ColorMapList.push_back("None");

    //筛选符合条件文件
    QStringList CMfullPathList;
    QDir colorMapDir(path);
    if (colorMapDir.exists()) {
        m_ColorMapDirPath = path;
        colorMapDir.setFilter(QDir::Files);
        auto cmFileList = colorMapDir.entryInfoList();
        for (auto oneInfo : cmFileList) {
            if (oneInfo.size() == m_ColorMapFileSize && oneInfo.suffix() == "cm") {
                CMfullPathList.push_back(oneInfo.absoluteFilePath());
            }
        }
    }
    else {
        CyMediaLog::instance().log_printf_Warning(
            "[ColorMap] directory not found: %s", path.toUtf8().constData());
    }
    //读取文件数据
    if (CMfullPathList.size()) {
        QFile oneCMFile;
        for (auto oneCMPath : CMfullPathList) {
            oneCMFile.setFileName(oneCMPath);
            if (oneCMFile.open(QIODevice::ReadOnly)) {
                m_ColorMapList.push_back(QFileInfo(oneCMPath).baseName());
                oneCMFile.close();
            }
            else {
                CyMediaLog::instance().log_printf_Warning(
                    "[ColorMap] cannot open colormap file: %s",
                    oneCMPath.toUtf8().constData());
            }
        }
    }
    m_ColorMapData_Width = m_ColorMapFileSize / 3;
    m_ColorMapData_Height = 1;
    m_ColorMapIndex = 0;
    CyMediaLog::instance().log_printf_Info(
        "[ColorMap] loaded %d map(s) from %s",
        m_ColorMapList.size() - 1, path.toUtf8().constData());
}

CyMediaDisViewBckDraw::ShaderVariant CyMediaDisViewBckDraw::determineShaderVariant(const CyMedia::ImageShowInfo& info) {
    if (info.format == CyMedia::MONO_OVERSIZE) {
        return ShaderVariant::MONO_OVERSIZE;
    }
    else if (info.isRGB() || info.isRGBA()) {
        return ShaderVariant::RGB;
    }
    else if (info.isBayer()) {
        return ShaderVariant(mDemosaicMethod + int(ShaderVariant::BAYER_NONE));
    }
    else {
        switch (info.format) {
            case CyMedia::FOURCC_YUY2:
            case CyMedia::FOURCC_YVYU: {
                return ShaderVariant::YUV_PACKED;
            }
            case CyMedia::FOURCC_I422:
            case CyMedia::FOURCC_YV16:
            case CyMedia::FOURCC_I420:
            case CyMedia::FOURCC_YV12: {
                return ShaderVariant::YUV_PLANAR;
            }
            case CyMedia::FOURCC_NV12:
            case CyMedia::FOURCC_NV21: {
                return ShaderVariant::YUV_SEMIPLANAR;
            }
        }
    }

    return ShaderVariant::MONO;
}

void CyMediaDisViewBckDraw::loadCommonShader() {
    if (false == m_commonFragmentSource.isEmpty()) return;
    QFile file(m_glslPathPrefixStr + "Fragment_Common.c");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream stream(&file);
        m_commonFragmentSource = stream.readAll();
        file.close();
        CyMediaLog::instance().log_printf_Debug(
            "[Shader] common fragment loaded: %lld bytes",
            static_cast<long long>(m_commonFragmentSource.size()));
    }
    else {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] cannot open common fragment: %s",
            (m_glslPathPrefixStr + "Fragment_Common.c").toUtf8().constData());
    }
}

QString CyMediaDisViewBckDraw::loadFragmentShaderSource(ShaderVariant variant) {
    QString fileName;
    switch (variant) {
    case CyMediaDisViewBckDraw::MONO: fileName = "Fragment_Mono.c"; break;
    case CyMediaDisViewBckDraw::MONO_OVERSIZE:fileName = "Fragment_Mono_OverSize.c"; break;
    case CyMediaDisViewBckDraw::RGB:fileName = "Fragment_RGB.c"; break;
    case CyMediaDisViewBckDraw::BAYER_NONE:fileName = "Fragment_Mono.c"; break;
    case CyMediaDisViewBckDraw::BAYER_BILINEAR:fileName = "Fragment_Bayer_Bilinear.c"; break;
    case CyMediaDisViewBckDraw::BAYER_MALVAR:fileName = "Fragment_Bayer_Malvar.c"; break;
    case CyMediaDisViewBckDraw::BAYER_AHD:fileName = "Fragment_Bayer_AHD.c"; break;
    case CyMediaDisViewBckDraw::YUV_PACKED:fileName = "Fragment_YUV_Packed.c"; break;
    case CyMediaDisViewBckDraw::YUV_PLANAR:fileName = "Fragment_YUV_Planar.c"; break;
    case CyMediaDisViewBckDraw::YUV_SEMIPLANAR:fileName = "Fragment_YUV_SemiPlanar.c"; break;
    default:
        CyMediaLog::instance().log_printf_Error(
            "[Shader] unsupported shader variant: %d", int(variant));
        return QString();
    }

    const QString fullPath = m_glslPathPrefixStr + fileName;
    QFile file(fullPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] cannot open fragment shader: %s (%s)",
            fullPath.toUtf8().constData(), file.errorString().toUtf8().constData());
        return QString();
    }
    QTextStream stream(&file);
    return stream.readAll();
}

bool CyMediaDisViewBckDraw::recompileShader(QOpenGLExtraFunctions* f, CyMediaDisViewBckDraw::oneTexturePara* para) {
    if (!para) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] recompile skipped: null texture parameter");
        return false;
    }
    const CyMedia::ImageShowInfo& info = para->showInfo;
    ShaderVariant newVariant = determineShaderVariant(info);
    if (newVariant == m_currentShaderType) {
        return true; // 无需重新编译
    }
    QString src = loadFragmentShaderSource(newVariant);
    if (src.isEmpty()) return false;
    QElapsedTimer timer;
    timer.start();
    QOpenGLShaderProgram* newProgram = new QOpenGLShaderProgram;
    newProgram->create();
    if (!newProgram->addShaderFromSourceCode(QOpenGLShader::Vertex, vertexShaderSource)) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] vertex compile failed: %s", newProgram->log().toUtf8().constData());
        showGlslError(tr("vertex shader"), newProgram->log());
        delete newProgram;
        return false;
    }
    if (!newProgram->addShaderFromSourceCode(QOpenGLShader::Fragment, m_commonFragmentSource + src)) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] fragment compile failed (variant=%d): %s",
            int(newVariant), newProgram->log().toUtf8().constData());
        showGlslError(tr("Fragment shader"), newProgram->log());
        delete newProgram;
        return false;
    }
    if (!newProgram->link()) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] program link failed (variant=%d): %s",
            int(newVariant), newProgram->log().toUtf8().constData());
        showGlslError(tr("GL Program link"), newProgram->log());
        delete newProgram;
        return false;
    }
    CyMediaLog::instance().log_printf_Debug(
        "[Shader] program variant=%d compiled in %lld ms",
        int(newVariant), timer.elapsed());
    // 替换当前程序
    f->glUseProgram(0);
    if (m_shader_program) delete m_shader_program;
    m_shader_program = newProgram;
    //m_shader_program->enableAttributeArray(0);
    //m_shader_program->setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(VerticesAndTextureCoord));
    //m_shader_program->enableAttributeArray(1);
    //m_shader_program->setAttributeBuffer(1, GL_FLOAT, sizeof(QVector3D), 2, sizeof(VerticesAndTextureCoord));

    //重新获取uniform位置
    f->glUseProgram(m_shader_program->programId());
    upUniforLocation(m_shader_program);
    //设置纹理采样器
    upShaderUniformSampler(f);
    //更新状态
    para->isReBiuld = true;
    m_currentShaderType = newVariant;
    return true;
}

void CyMediaDisViewBckDraw::upUniforLocation(QOpenGLShaderProgram* program) {
    uniform_texture = program->uniformLocation("texture");
    uniform_textureU = program->uniformLocation("textureU");
    uniform_textureV = program->uniformLocation("textureV");
    uniform_texture_colormap = program->uniformLocation("texture_ColorMap");
    uniform_m_matrix = program->uniformLocation("m_matrix");
    uniform_zoomValue = program->uniformLocation("zoomValue");
    uniform_colorType = program->uniformLocation("colorType");
    uniform_bayerPatter = program->uniformLocation("bayerPatter");
    uniform_demosacFunc = program->uniformLocation("demosacFunc");
    uniform_YUVMethod = program->uniformLocation("YUVMethod");
    uniform_nbits = program->uniformLocation("nbits");
    uniform_nWidth = program->uniformLocation("nWidth");
    uniform_nHeight = program->uniformLocation("nHeight");
    uniform_bitMul = program->uniformLocation("bitMul");
    uniform_colorMapIndex = program->uniformLocation("colorMapIndex");
    uniform_stretchType = program->uniformLocation("stretchType");
    uniform_stretchPara = program->uniformLocation("stretchPara");
}

bool CyMediaDisViewBckDraw::makeOffSurface(QOpenGLContext* ctx) {
    if (!ctx || !ctx->isValid()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] makeOffSurface failed: invalid context");
        return false;
    }
    // 确保表面有效，若无效则重建
    if (!m_offscreenSurface || !m_offscreenSurface->isValid()) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] offscreen surface invalid, recreating");
        recreateOffscreenSurface(ctx->format());
    }
    // 如果当前上下文已是目标上下文，则无需切换
    if (QOpenGLContext::currentContext() == ctx) {
        return true;
    }
    // 先解绑当前上下文（避免残留）
    if (QOpenGLContext::currentContext()) {
        QOpenGLContext::currentContext()->doneCurrent();
    }
    // 尝试绑定
    if (!ctx->makeCurrent(m_offscreenSurface)) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] makeCurrent failed, recreating surface");
        recreateOffscreenSurface(ctx->format());
        if (!ctx->makeCurrent(m_offscreenSurface)) {
            CyMediaLog::instance().log_printf_Error(
                "[Render] makeCurrent still failed after recreating surface");
            return false;
        }
    }
    return true;
}

void CyMediaDisViewBckDraw::recreateOffscreenSurface(const QSurfaceFormat& format) {
    if (m_offscreenSurface) {
        if (QOpenGLContext::currentContext()) {
            QOpenGLContext::currentContext()->doneCurrent();
        }
        delete m_offscreenSurface;
        m_offscreenSurface = nullptr;
    }
    m_offscreenSurface = new QOffscreenSurface();
    m_offscreenSurface->setFormat(format);
    m_offscreenSurface->create();
    if (!m_offscreenSurface->isValid()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] recreated offscreen surface is still invalid");
    }
}

bool CyMediaDisViewBckDraw::initglsl(QOpenGLExtraFunctions* f) {
    // 加载顶点着色器
    if (vertexShaderSource.isEmpty()) {
        const QString vertexPath = m_glslPathPrefixStr + "Vertex.c";
        QFile vertexFile(vertexPath);
        if (vertexFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream stream(&vertexFile);
            stream.setCodec("UTF-8");
            vertexShaderSource = stream.readAll();
            vertexFile.close();
        }
        else {
            CyMediaLog::instance().log_printf_Error(
                "[Shader] cannot open vertex shader: %s",
                vertexPath.toUtf8().constData());
            return false;
        }
    }
    if (vertexShaderSource.isEmpty()) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] vertex shader source is empty");
        return false;
    }
    //加载公共片元着色器
    loadCommonShader();
    if (m_commonFragmentSource.isEmpty()) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] common fragment source is empty");
        return false;
    }
    //编译
    if (false == recompileShader(f, &m_textureInfo[0])) {
        CyMediaLog::instance().log_printf_Error(
            "[Shader] initial program compilation failed");
        return false;
    }
    upShaderUniformSampler(f);

    return true;
}

void CyMediaDisViewBckDraw::initVertex(QOpenGLExtraFunctions* f, const CyMedia::ImageShowInfo& info) {
    //顶点初始化
    m_vertex_current_w = info.width;
    m_vertex_current_h = info.height;

    m_verticesArray[0] = { QVector3D(0, 0, 0.0f),  QVector2D(0.0f, 0.0f) };  // v0
    m_verticesArray[1] = { QVector3D(m_vertex_current_w, 0,5.0f),  QVector2D(1.0, 0.0f) };  // v1
    m_verticesArray[2] = { QVector3D(0,m_vertex_current_h, 5.0f),  QVector2D(0.0f, 1.0) };  // v2
    m_verticesArray[3] = { QVector3D(m_vertex_current_w, m_vertex_current_h, 5.0f),QVector2D(1.0, 1.0) };  // v3

    // Create VAB, VBO, EBO
    pVAO = new QOpenGLVertexArrayObject;
    pVBO = new QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
    pVBO->setUsagePattern(QOpenGLBuffer::DynamicDraw);
    pEBO = new QOpenGLBuffer(QOpenGLBuffer::IndexBuffer);
    if (!pVAO->create() || !pVBO->create() || !pEBO->create()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] create VAO/VBO/EBO failed (VAO=%d VBO=%d EBO=%d)",
            int(pVAO->isCreated()), int(pVBO->isCreated()), int(pEBO->isCreated()));
        return;
    }

    QOpenGLVertexArrayObject::Binder vaobinder(pVAO);
    // Binding VBO
    pVBO->bind();
    pVBO->allocate(m_verticesArray, sizeof(VerticesAndTextureCoord) * 4);
    // Binding EBO
    pEBO->bind();
    pEBO->allocate(m_indicesArray, sizeof(GLushort) * 4);
    // set data properties
    m_shader_program->enableAttributeArray(0);
    m_shader_program->setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(VerticesAndTextureCoord));
    m_shader_program->enableAttributeArray(1);
    m_shader_program->setAttributeBuffer(1, GL_FLOAT, sizeof(QVector3D), 2, sizeof(VerticesAndTextureCoord));
    vaobinder.release();
}

void CyMediaDisViewBckDraw::upVertex(QOpenGLExtraFunctions* f, int width, int height, int packedW, int packedH) {
    if (!pVBO) return;
    CyMediaLog::instance().log_printf_Debug(
        "[Render] upVertex: width=%d height=%d", width, height);
    float usetWmul = width * 1.0 / packedW;
    float usetHmul = height * 1.0 / packedH;
    m_verticesArray[0] = { QVector3D(0, 0, 0.0f),  QVector2D(0.0f, 0.0f) };  // v0
    m_verticesArray[1] = { QVector3D(width, 0,5.0f),  QVector2D(usetWmul, 0.0f) };  // v1
    m_verticesArray[2] = { QVector3D(0,height, 5.0f),  QVector2D(0.0f, usetHmul) };  // v2
    m_verticesArray[3] = { QVector3D(width, height, 5.0f),QVector2D(usetWmul, usetHmul) };  // v3

    m_vertex_current_w = width;
    m_vertex_current_h = height;
    m_vertex_current_w_packed = packedW;
    m_vertex_current_h_packed = packedH;

    QOpenGLVertexArrayObject::Binder vaobinder(pVAO);
    pVBO->bind();
    pVBO->write(0, m_verticesArray, sizeof(VerticesAndTextureCoord) * 4);
    pVBO->release();
}

void CyMediaDisViewBckDraw::initTexture(QOpenGLExtraFunctions* f) {
    //image
    for (int i = 0; i < 2; i++) {
        oneTexturePara* pTex = &m_textureInfo[i];
        initTextureOne(f, pTex);
    }
    //ColorMap
    pTexture_ColorMap = new QOpenGLTexture(QOpenGLTexture::Target2D);
    if (!pTexture_ColorMap->create()) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] colormap texture creation failed");
    }
    f->glActiveTexture(GL_TEXTURE3);
    f->glBindTexture(GL_TEXTURE_2D, pTexture_ColorMap->textureId());
    // Texture filtering method
    //用硬件线性过滤在相邻 LUT 项之间插值，高位灰度不再被截成 256 级色带。
    pTexture_ColorMap->setMagnificationFilter(QOpenGLTexture::Linear);
    pTexture_ColorMap->setMinificationFilter(QOpenGLTexture::Linear);
    // Texture wrapping
    pTexture_ColorMap->setWrapMode(QOpenGLTexture::ClampToEdge);
    if (m_ColorMapData) {
        f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_ColorMapData_Width, m_ColorMapData_Height,
            0, GL_RGBA, GL_UNSIGNED_BYTE, m_ColorMapData);
        GLenum glerr = CYMEDIA_GL_GET_ERROR(f);
        if (glerr != GL_NO_ERROR) {
            CyMediaLog::instance().log_printf_Warning(
                "[Render] glTexImage2D(colormap) failed: glErr=0x%04X, %dx%d",
                unsigned(glerr), m_ColorMapData_Width, m_ColorMapData_Height);
        }
    }
    else {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] no colormap data, colormap disabled");
    }
}

void CyMediaDisViewBckDraw::initTextureOne(QOpenGLExtraFunctions* f, oneTexturePara* pTex, bool allocaMem /*= false*/) {
    //主纹理
    if (!pTex->glTexture) {
        pTex->glTexture = new QOpenGLTexture(QOpenGLTexture::Target2D);
        if (!pTex->glTexture->create()) {
            CyMediaLog::instance().log_printf_Error(
                "[Render] main texture creation failed (w=%d h=%d)",
                pTex->showInfo.width, pTex->showInfo.height);
        }
        f->glActiveTexture(GL_TEXTURE0);
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTexture->textureId());
        // 设置过滤/包裹
        pTex->glTexture->setMagnificationFilter(QOpenGLTexture::Nearest); // GL_NEAREST：临近插值，容易看出像素点
        pTex->glTexture->setMinificationFilter(QOpenGLTexture::Linear);  // GL_LINEAR：线性插值，平滑模糊
        // 设置环绕模式
        pTex->glTexture->setWrapMode(QOpenGLTexture::ClampToEdge);
    }
    // 分配内存
    if (allocaMem) {
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTexture->textureId());

        int allocW, allocH;
        if (pTex->showInfo.format == CyMedia::MONO_OVERSIZE
            && pTex->packTexWidth > 0 && pTex->packTexHeight > 0) {
            allocW = pTex->packTexWidth;
            allocH = pTex->packTexHeight;
        }
        else {
            allocW = pTex->packTexWidth;
            allocH = pTex->packTexHeight;
        }

        f->glTexImage2D(GL_TEXTURE_2D, 0, pTex->textureInternalFormat,
            allocW, allocH, 0,
            pTex->textureFormat, pTex->textureType, nullptr);

        GLenum glerr = CYMEDIA_GL_GET_ERROR(f);
        if (glerr != GL_NO_ERROR) {
            CyMediaLog::instance().log_printf_Error(
                "[Render] allocate main texture failed: glErr=0x%04X, %dx%d",
                unsigned(glerr), allocW, allocH);
        }
    }
    //U 纹理
    if (pTex->useUTex) {
        if (!pTex->glTextureU) {
            pTex->glTextureU = new QOpenGLTexture(QOpenGLTexture::Target2D);
            if (!pTex->glTextureU->create()) {
                CyMediaLog::instance().log_printf_Error(
                    "[Render] U texture creation failed (w=%d h=%d)",
                    pTex->uTex_width, pTex->uTex_height);
            }
            f->glActiveTexture(GL_TEXTURE1);
            f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureU->textureId());
            // 设置过滤/包裹
            pTex->glTextureU->setMagnificationFilter(QOpenGLTexture::Nearest);
            pTex->glTextureU->setMinificationFilter(QOpenGLTexture::Linear);
            // 设置环绕模式
            pTex->glTextureU->setWrapMode(QOpenGLTexture::ClampToEdge);
        }
        // 分配内存
        if (allocaMem) {
            f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureU->textureId());
            f->glTexImage2D(GL_TEXTURE_2D, 0, pTex->uvInternalFormat,
                pTex->uTex_width, pTex->uTex_height, 0, pTex->uvFormat, pTex->uvType, nullptr);
            GLenum glerr = CYMEDIA_GL_GET_ERROR(f);
            if (glerr != GL_NO_ERROR) {
                CyMediaLog::instance().log_printf_Error(
                    "[Render] allocate U texture failed: glErr=0x%04X, %dx%d",
                    unsigned(glerr), pTex->uTex_width, pTex->uTex_height);
            }
        }
    }
    //不使用则删除？
    else {
        if (pTex->glTextureU) {
            pTex->glTextureU->destroy();
            delete pTex->glTextureU;
            pTex->glTextureU = nullptr;
        }
    }

    //V 纹理
    if (pTex->useVTex) {
        if (!pTex->glTextureV) {
            pTex->glTextureV = new QOpenGLTexture(QOpenGLTexture::Target2D);
            if (!pTex->glTextureV->create()) {
                CyMediaLog::instance().log_printf_Error(
                    "[Render] V texture creation failed (w=%d h=%d)",
                    pTex->vTex_width, pTex->vTex_height);
            }
            f->glActiveTexture(GL_TEXTURE2);
            f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureV->textureId());
            // 设置过滤/包裹
            pTex->glTextureV->setMagnificationFilter(QOpenGLTexture::Nearest);
            pTex->glTextureV->setMinificationFilter(QOpenGLTexture::Linear);
            // 设置环绕模式
            pTex->glTextureV->setWrapMode(QOpenGLTexture::ClampToEdge);
        }
        // 分配内存
        if (allocaMem) {
            f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureV->textureId());
            f->glTexImage2D(GL_TEXTURE_2D, 0, pTex->uvInternalFormat,
                pTex->vTex_width, pTex->vTex_height, 0, pTex->uvFormat, pTex->uvType, nullptr);
            GLenum glerr = CYMEDIA_GL_GET_ERROR(f);
            if (glerr != GL_NO_ERROR) {
                CyMediaLog::instance().log_printf_Error(
                    "[Render] allocate V texture failed: glErr=0x%04X, %dx%d",
                    unsigned(glerr), pTex->vTex_width, pTex->vTex_height);
            }
        }
    }
    //不使用则删除？
    else {
        if (pTex->glTextureV) {
            pTex->glTextureV->destroy();
            delete pTex->glTextureV;
            pTex->glTextureV = nullptr;
        }
    }
}

bool CyMediaDisViewBckDraw::upTexture(QOpenGLExtraFunctions* f, int backIdx, CyMedia::ImageShowInfo info, uint8_t* data) {
    oneTexturePara* pTex = &m_textureInfo[backIdx];
    GLenum glerr = GL_NO_ERROR;
    int newWidth = info.width;
    int newHeight = info.height;
    // 超大灰度图会被就地标记成 MONO_OVERSIZE 并按 RGBA 打包上传，但外部下一帧仍然传 MONO。
    // 直接拿 pTex->showInfo 和 incoming info 比较会永远判定“信息变化”，
    // 导致每帧都重走 updateTextureFormat + initTextureOne（每帧 glTexImage2D 重新分配）。
    // 比较前把 incoming 的 format 归一化成当前纹理的打包格式。
    CyMedia::ImageShowInfo cmpInfo = info;
    if (pTex->showInfo.format == CyMedia::MONO_OVERSIZE && info.isMono()) {
        cmpInfo.format = CyMedia::MONO_OVERSIZE;
    }
    // 信息变化 更新纹理参数
    bool imag_infoChange = (pTex->showInfo != cmpInfo) || m_forceInfoUpdate;
    //信息未变，且已超限
    if (false == imag_infoChange && true == m_bIsOVerSize) return false;
    //重新分配尺寸
    if (imag_infoChange) {
        //copy新的信息
        memcpy(&pTex->showInfo, &info, sizeof(CyMedia::ImageShowInfo));
        m_bIsOVerSize = newWidth > m_gl_texture_max_size || newHeight > m_gl_texture_max_size;
        bool tOverSize = m_bIsOVerSize;
        //如果超限且是灰度图可按RGBA传输
        if (m_bIsOVerSize) {
            if (info.isMono()) {
                // 超限灰度图按照RGBA打包：每 texel 装4个灰度像素
                qint64 totalPixels = qint64(newWidth) * newHeight;
                qint64 maxTexels = qint64(m_gl_texture_max_size) * m_gl_texture_max_size;
                qint64 needTexels = (totalPixels + 3) / 4;  // ceil
                if (needTexels <= maxTexels) {
                    m_bIsOVerSize = false;
                    pTex->showInfo.format = CyMedia::MONO_OVERSIZE;
                    pTex->glslNcolor = CyMedia::MONO_OVERSIZE;
                    CyMediaLog::instance().log_printf_Info(
                        "[Render] texture oversized, packed via RGBA: %dx%d -> %lld texels",
                        newWidth, newHeight, static_cast<long long>(needTexels));
                }
            }
        }
        //否则不处理
        if (m_bIsOVerSize) {
            QString errTxt = QString("currentSize(%1*%2) maxSize(%3*%4)").arg(newWidth).arg(newHeight).arg(m_gl_texture_max_size).arg(m_gl_texture_max_size);
            if (false == m_message_overSize->isVisible() || errTxt != m_message_overSize->text()) {
                CyMediaLog::instance().log_printf_Warning(
                    "[Render] texture size over limit: %s", errTxt.toUtf8().constData());
                emit textureSizeOver(true, errTxt);
            }
            return false;
        }
        //隐藏超限警告
        if (m_message_overSize->isVisible()) {
            emit textureSizeOver(false, "");
        }

        //更新格式数据
        updateTextureFormat(pTex->showInfo, backIdx, tOverSize);
        if (pTex->needUpImageInfo == false) {
            pTex->needUpImageInfo = true;
        }

        //重新初始化纹理
        initTextureOne(f, pTex, true);
        CyMediaLog::instance().log_printf_Debug(
            "[Render] texture reallocated: %dx%d bit=%d format=%d",
            newWidth, newHeight, int(pTex->showInfo.bit), int(pTex->showInfo.format));
        m_forceInfoUpdate = true;
    }
    //和上一帧前台纹理信息不同也需要更新
    if (pTex->needUpImageInfo == false) {
        pTex->needUpImageInfo = (pTex->showInfo != m_textureInfo[1 - backIdx].showInfo);
    }
    //更新纹理
    //主纹理(Y 或 Packed)
    f->glBindTexture(GL_TEXTURE_2D, pTex->glTexture->textureId());
    if (pTex->showInfo.format != CyMedia::MONO_OVERSIZE) {
        f->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
            pTex->packTexWidth,
            pTex->packTexHeight,
            pTex->textureFormat, pTex->textureType, data);
        glerr = CYMEDIA_GL_GET_ERROR(f);
        if (glerr != GL_NO_ERROR) {
            CyMediaLog::instance().log_printf_Warning(
                "[Render] glTexSubImage2D(main) failed: glErr=0x%04X, %dx%d",
                unsigned(glerr), info.width, info.height);
            return false;
        }
    }
    else {
        // -------- 超尺寸：线性打包，每 4 个灰度像素 -> 1 个 RGBA texel --------
        const qint64 totalPixels = qint64(info.width) * info.height;
        const int texW = pTex->packTexWidth;

        int cpp = 1;
        if (pTex->textureType == GL_UNSIGNED_SHORT) cpp = 2;
        else if (pTex->textureType == GL_UNSIGNED_INT
            || pTex->textureType == GL_INT)            cpp = 4;

        // (1) 完整 texel 行直接从 data 上传（无越界读）
        const qint64 fullTexels = totalPixels / 4;      // 完整 texel 数
        const int    fullRows = int(fullTexels / texW);
        if (fullRows > 0) {
            f->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
                texW, fullRows,
                pTex->textureFormat, pTex->textureType, data);
            glerr = CYMEDIA_GL_GET_ERROR(f);
            if (glerr != GL_NO_ERROR) {
                CyMediaLog::instance().log_printf_Warning(
                    "[Render] glTexSubImage2D(oversize/full) failed: glErr=0x%04X",
                    unsigned(glerr));
                return false;
            }
        }

        // (2) 尾部（最多一整行 + 残 1 个 texel）通过临时缓冲补齐（零填充）
        const qint64 consumedPixels = qint64(fullRows) * texW * 4;
        const qint64 remainingPixels = totalPixels - consumedPixels;
        if (remainingPixels > 0) {
            int tailTexels = int((remainingPixels + 3) / 4);
            if (tailTexels > texW) tailTexels = texW;   // 安全钳位
            const qint64 tailBytes = qint64(tailTexels) * 4 * cpp;

            if (pTex->packBuffer.size() < tailBytes) {
                pTex->packBuffer.resize(int(tailBytes));
            }
            memset(pTex->packBuffer.data(), 0, int(tailBytes));
            memcpy(pTex->packBuffer.data(),
                data + consumedPixels * cpp,
                int(remainingPixels * cpp));

            f->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, fullRows,
                tailTexels, 1,
                pTex->textureFormat, pTex->textureType,
                pTex->packBuffer.constData());
            glerr = CYMEDIA_GL_GET_ERROR(f);
            if (glerr != GL_NO_ERROR) {
                CyMediaLog::instance().log_printf_Warning(
                    "[Render] glTexSubImage2D(oversize/tail) failed: glErr=0x%04X",
                    unsigned(glerr));
                return false;
            }
        }
    }
    //U 纹理 (U/UV)
    if (pTex->useUTex) {
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureU->textureId());
        f->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
            pTex->uTex_width,
            pTex->uTex_height,
            pTex->uvFormat, pTex->uvType, data + pTex->uTexDataOffset);
        glerr = CYMEDIA_GL_GET_ERROR(f);
        if (glerr != GL_NO_ERROR) {
            CyMediaLog::instance().log_printf_Warning(
                "[Render] glTexSubImage2D(U) failed: glErr=0x%04X, %dx%d",
                unsigned(glerr), pTex->uTex_width, pTex->uTex_height);
            return false;
        }
    }
    //V 纹理
    if (pTex->useVTex) {
        f->glBindTexture(GL_TEXTURE_2D, pTex->glTextureV->textureId());
        f->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0,
            pTex->vTex_width,
            pTex->vTex_height,
            pTex->uvFormat, pTex->uvType, data + pTex->vTexDataOffset);
        glerr = CYMEDIA_GL_GET_ERROR(f);
        if (glerr != GL_NO_ERROR) {
            CyMediaLog::instance().log_printf_Warning(
                "[Render] glTexSubImage2D(V) failed: glErr=0x%04X, %dx%d",
                unsigned(glerr), pTex->vTex_width, pTex->vTex_height);
            return false;
        }
    }
    return true;
}

void CyMediaDisViewBckDraw::clearGL() {
    if (m_gl_init) {
        m_gl_init = false;
        if (!m_ctx_main) {
            CyMediaLog::instance().log_printf_Warning(
                "[Render] clearGL skipped: main context is already null");
            return;
        }
        m_ctx_main->makeCurrent(m_offscreenSurface);
        QOpenGLExtraFunctions* f = m_ctx_main->extraFunctions(); f->initializeOpenGLFunctions();
        delete m_shader_program; m_shader_program = nullptr;
        delete pVAO; pVAO = nullptr;
        delete pVBO; pVBO = nullptr;
        delete pEBO; pEBO = nullptr;
        for (int i = 0; i < 2; i++) {
            if (m_textureInfo[i].glTexture) { delete m_textureInfo[i].glTexture; m_textureInfo[i].glTexture = nullptr; }
            // U/V 平面纹理（YUV 平面/半平面格式）此前没有释放：每次清理视图都泄漏两张纹理。
            // 当前上下文在上面已经 makeCurrent，可以安全 destroy。
            if (m_textureInfo[i].glTextureU) {
                m_textureInfo[i].glTextureU->destroy();
                delete m_textureInfo[i].glTextureU;
                m_textureInfo[i].glTextureU = nullptr;
            }
            if (m_textureInfo[i].glTextureV) {
                m_textureInfo[i].glTextureV->destroy();
                delete m_textureInfo[i].glTextureV;
                m_textureInfo[i].glTextureV = nullptr;
            }
        }
        delete pTexture_ColorMap; pTexture_ColorMap = nullptr;
        m_ctx_main->doneCurrent();

        delete m_offscreenSurface;m_offscreenSurface = nullptr;
        m_ctx_main = nullptr;
        CyMediaLog::instance().log_printf_Debug(
            "[Render] GL resources released");
    }
}

void CyMediaDisViewBckDraw::updateTextureFormat(const CyMedia::ImageShowInfo& info, int idx, bool oversize/* = false*/) {
    oneTexturePara* pTex = &m_textureInfo[idx];

    pTex->glslNcolor = info.format;
    pTex->packTexWidth = info.width;
    pTex->packTexHeight = info.height;
    pTex->bitMul = 1.0;
    if (info.bit > 8 && info.bit < 16) {
        pTex->bitMul = 65535.0f / float(info.bitRange());
    }
    else if (info.bit > 16 && info.bit <= 31) {
        pTex->bitMul = INT_MAX * 1.0f / float(info.bitRange());
    }
    else if (info.bit > 31) {
        // 着色器位深缩放按 31 位设计，超过 31 位时保持 1.0，避免未定义移位。
        CyMediaLog::instance().log_printf_Warning(
            "[Render] bit depth %d exceeds 31, bitMul fallback to 1.0", int(info.bit));
        pTex->bitMul = 1.0f;
    }
    pTex->useUTex = false;
    pTex->useVTex = false;

    //MONO/BAYER
    if (info.isMono() || info.isBayer()) {
        pTex->textureFormat = GL_RED;
        if (info.bit <= 8) {
            pTex->textureInternalFormat = GL_R8;
            pTex->textureType = GL_UNSIGNED_BYTE;
        }
        else if (info.bit <= 16) {
            pTex->textureInternalFormat = GL_R16;
            pTex->textureType = GL_UNSIGNED_SHORT;
        }
        else {
            pTex->textureInternalFormat = GL_R32F;
            pTex->textureType = GL_INT;
        }
        if (oversize) {
            pTex->textureInternalFormat = GL_RGBA;
            pTex->textureFormat = GL_RGBA;
            if (info.bit <= 8) pTex->textureType = GL_UNSIGNED_BYTE;
            else if (info.bit <= 16) pTex->textureType = GL_UNSIGNED_SHORT;
            else if (info.bit < 32) pTex->textureType = GL_INT;

            // ---- 计算打包纹理尺寸（尽量方形；且保证不超限） ----
            qint64 totalPixels = qint64(info.width) * info.height;
            qint64 totalTexels = (totalPixels + 3) / 4;              // ceil
            const int maxSize = m_gl_texture_max_size;
            int tw = int(std::ceil(std::sqrt(double(totalTexels)))); // 尽量方形
            if (tw > maxSize) tw = maxSize;
            int minTw = int((totalTexels + maxSize - 1) / maxSize);  // 保证高度不超限
            if (tw < minTw) tw = minTw;
            if (tw > maxSize) tw = maxSize;
            int th = int((totalTexels + tw - 1) / tw);

            pTex->packTexWidth = tw;
            pTex->packTexHeight = th;

            pTex->glslNcolor = CyMedia::MONO_OVERSIZE;
        }
    }
    // RGB
    else if (info.isRGB()) {
        pTex->textureInternalFormat = GL_RGB;
        pTex->textureFormat = GL_RGB; if (info.format == CyMedia::BGR) pTex->textureFormat = GL_BGR;

        if (info.bit <= 8) pTex->textureType = GL_UNSIGNED_BYTE;
        else if (info.bit <= 16) pTex->textureType = GL_UNSIGNED_SHORT;
        else pTex->textureType = GL_INT;
    }
    // RGBA
    else if (info.isRGBA()) {
        pTex->textureInternalFormat = GL_RGBA;
        pTex->textureFormat = GL_RGBA;

        if (info.bit <= 8) pTex->textureType = GL_UNSIGNED_BYTE;
        else if (info.bit <= 16) pTex->textureType = GL_UNSIGNED_SHORT;
        else pTex->textureType = GL_INT;
    }
    // yuv
    else if (info.isYUV()) {
        if (info.isYUV_Packed()) {
            // Packed: YUY2 / YVYU，单纹理，宽度双倍
            pTex->packTexWidth *= 2.0f;
            pTex->textureInternalFormat = GL_R8;
            pTex->textureFormat = GL_RED;
            pTex->textureType = GL_UNSIGNED_BYTE;
            return;
        }
        else if (info.isYUV_Planar()) {
            // 三平面：Y, U, V 均为单通道
            pTex->textureInternalFormat = GL_R8;
            pTex->textureFormat = GL_RED;
            pTex->textureType = GL_UNSIGNED_BYTE;

            // U/V 平面格式相同
            pTex->useUTex = true;
            pTex->useVTex = true;

            int ySize = info.width * info.height;
            int uvSize = (info.width / 2) * (info.height / ((info.format == CyMedia::FOURCC_I420 || info.format == CyMedia::FOURCC_YV12) ? 2 : 1));
            pTex->uTexDataOffset = ySize;
            pTex->vTexDataOffset = ySize + uvSize;

            pTex->uTex_width = pTex->vTex_width = pTex->showInfo.width / 2;
            pTex->uTex_height = pTex->vTex_height = pTex->showInfo.height;
            if (pTex->showInfo.format == CyMedia::FOURCC_I420 || pTex->showInfo.format == CyMedia::FOURCC_YV12)
                pTex->uTex_height = pTex->vTex_height = pTex->showInfo.height / 2;

            pTex->uvInternalFormat = GL_R8;
            pTex->uvFormat = GL_RED;
            pTex->uvType = pTex->textureType;
            return;
        }
        else if (info.isYUV_SemiPlanar()) {
            // NV12/NV21：Y 平面单通道，UV 平面双通道 RG
            pTex->textureInternalFormat = GL_R8;
            pTex->textureFormat = GL_RED;
            pTex->textureType = GL_UNSIGNED_BYTE;

            //只用U纹理装UV平面
            pTex->useUTex = true;
            pTex->useVTex = false;

            pTex->uTexDataOffset = info.width * info.height;

            pTex->uTex_width = (pTex->showInfo.width + 1) / 2;
            pTex->uTex_height = (pTex->showInfo.height + 1) / 2;

            pTex->uvInternalFormat = GL_RG8;
            pTex->uvFormat = GL_RG;
            pTex->uvType = pTex->textureType;
            return;
        }
    }
    else {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] unsupported pixel format for texture: format=%d bit=%d",
            int(info.format), int(info.bit));
    }
}

void CyMediaDisViewBckDraw::upShaderUniformSampler(QOpenGLExtraFunctions* f) {
    f->glUniform1i(uniform_texture, 0);
    f->glUniform1i(uniform_textureU, 1);
    f->glUniform1i(uniform_textureV, 2);
    f->glUniform1i(uniform_texture_colormap, 3);
}

void CyMediaDisViewBckDraw::upShaderUniformImageInfo(QOpenGLExtraFunctions* f, int idx, int colorType) {
    const auto& showInfo = m_textureInfo[idx].showInfo;
    //设置图像信息
    f->glUniform1i(uniform_nWidth, showInfo.width);
    f->glUniform1i(uniform_nHeight, showInfo.height);
    f->glUniform1i(uniform_nbits, showInfo.bit);
    f->glUniform1i(uniform_colorType, colorType);
    f->glUniform1i(uniform_bayerPatter, colorType - int(CyMedia::BAYERRG));
    f->glUniform1f(uniform_bitMul, m_textureInfo[idx].bitMul);
}

void CyMediaDisViewBckDraw::upShaderUniformOther(QOpenGLExtraFunctions* f, QMatrix4x4 mat, float zoom /*= 1.0f*/) {
    // 设置矩阵
    f->glUniformMatrix4fv(uniform_m_matrix, 1, GL_FALSE, mat.constData());
    f->glUniform1f(uniform_zoomValue, zoom);
    // 设置颜色格式转换方法
    f->glUniform1i(uniform_demosacFunc, int(mDemosaicMethod));
    f->glUniform1i(uniform_YUVMethod, int(m_yuv_trans_method));
    // 设置颜色映射
    f->glUniform1i(uniform_colorMapIndex, m_ColorMapIndex);
}

void CyMediaDisViewBckDraw::updateStretchUniforms(QOpenGLExtraFunctions* f) {
    auto program = m_shader_program->programId();

    f->glUniform1i(f->glGetUniformLocation(program, "stretchType"), int32_t(eStretchType));
    f->glUniform2f(f->glGetUniformLocation(program, "stretchPara"),
        stretchpara_K, stretchpara_C);
}

void CyMediaDisViewBckDraw::showGlslError(QString tiltle, QString txt) {
    if (m_message_glslError->isVisible()) return;
    m_message_glslError->setWindowTitle(tiltle);
    m_message_glslError->setText(txt);
    m_message_glslError->show();
}

void CyMediaDisViewBckDraw::showOverSizeError(QString Text) {
    m_message_overSize->setText(Text);
    m_message_overSize->show();
}

void CyMediaDisViewBckDraw::hideOverSizeError() {
    m_message_overSize->hide();
}

bool CyMediaDisViewBckDraw::upBackGround(CyMedia::ImageShowInfo info, uint8_t* data, QOpenGLContext* ctx) {
    Q_ASSERT_X(ctx != nullptr, "upBackGround", "Context must not be null!");
    if (!ctx) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] upBackGround failed: null context");
        return false;
    }
    if (!data) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] upBackGround failed: null image data (%dx%d)",
            info.width, info.height);
        return false;
    }
    if (!m_gl_init) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] upBackGround skipped: renderer is not initialized");
        return false;
    }
    // 与 drawBackground 互斥：从"挑后台纹理"到"写完并发布"这段期间，UI 不能切到这块纹理，
    // 否则会出现"边写边画"的半新半旧画面（撕裂）。
    QMutexLocker locker(&m_glMutex);
    if (false == makeOffSurface(ctx)) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] upBackGround failed: cannot make offscreen context current");
        return false;
    }
    QOpenGLExtraFunctions* f = ctx->extraFunctions();
    if (!f) {
        CyMediaLog::instance().log_printf_Error(
            "[Render] upBackGround failed: extraFunctions() is null");
        return false;
    }
    f->initializeOpenGLFunctions();

    //当前后台(空闲)纹理
    int backIdx = 1 - m_texture_front_Index.load();
    oneTexturePara* pTex = &m_textureInfo[backIdx];

    //更新纹理
    // 设置OpenGL1字节对齐(避免数据行字节数不是4对齐)，上传纹理后恢复4字节对齐，避免影响Qt文字等渲染
    f->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    bool upTextRe = upTexture(f, backIdx, info, data);//upTexture内部多次提前退出，在外部恢复4字节对齐，避免冗余代码
    f->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (false == upTextRe) return false;

    // 同一次 GL 提交内部的命令本就保序；跨上下文（上传上下文 -> 视图上下文）只要求
    // 命令已经提交，由驱动保证共享纹理的可见性，所以这里 flush 一次即可。
    // 原先在这里插 fence 并轮询等待 GPU 完成（最长 5ms + usleep），等完立刻 deleteSync，
    // 消费端从未真正等待过——纯属给上传线程加延迟。
    f->glFlush();

    f->glBindTexture(GL_TEXTURE_2D, 0);
    //f->glFlush();
    //f->glFinish();
    ctx->doneCurrent();
    //标记当前显示图像状态
    m_haveImage = true;
    m_forceInfoUpdate = false;
    // 上传完成后再发布"待呈现"索引：UI 只会切到已经写完的纹理。
    m_pendingIndex.store(backIdx, std::memory_order_release);
    if (!m_updatePosted.exchange(true)) {
        QMetaObject::invokeMethod(m_view->viewport(), "update", Qt::QueuedConnection);
    }
    texrureFpsCount++;
    return true;
}

void CyMediaDisViewBckDraw::clearBackGround() {
    m_haveImage = false;
    // 丢弃尚未呈现的帧，并允许下一次上传重新投递刷新
    m_pendingIndex.store(-1, std::memory_order_release);
    m_updatePosted.store(false);
    if (QThread::currentThread() == qApp->thread()) {
        if (m_view->viewport()) m_view->viewport()->update();
    }
}

int CyMediaDisViewBckDraw::backTextureIndex() {
    return 1 - m_texture_front_Index.load();
}

bool CyMediaDisViewBckDraw::haveImage() {
    return m_haveImage;
}

QOpenGLContext* CyMediaDisViewBckDraw::mainContext() {
    if (false == m_gl_init) return 0;
    return m_ctx_main;
}

CyMedia::StretchType CyMediaDisViewBckDraw::stretchType() {
    return eStretchType;
}

void CyMediaDisViewBckDraw::setStretchType(CyMedia::StretchType type) {
    if (eStretchType == type) return;
    eStretchType = type;
    upStretchValue = true;
}

void CyMediaDisViewBckDraw::setStreaChPara(uint32_t start /*= 0*/, uint32_t end /*= 0*/, uint32_t max /*= 0*/) {
    if (max == 0 || end <= start) {
        CyMediaLog::instance().log_printf_Warning(
            "[Render] invalid stretch range ignored: start=%u end=%u max=%u",
            start, end, max);
        return;
    }
    if (stretchpara_start == static_cast<int32_t>(start) &&
        stretchpara_end == static_cast<int32_t>(end) &&
        stretchpara_max == static_cast<int32_t>(max))
        return;

    stretchpara_start = static_cast<int32_t>(start);
    stretchpara_end = static_cast<int32_t>(end);
    stretchpara_max = static_cast<int32_t>(max);

    double ds = static_cast<double>(start) / stretchpara_max;
    double de = static_cast<double>(end) / stretchpara_max;
    stretchpara_K = 1.0 / (de - ds);
    stretchpara_C = -(stretchpara_K)*ds;

    CyMediaLog::instance().log_printf_Debug(
        "[Render] stretch range: %u..%u (max=%u, K=%.5f C=%.5f)",
        start, end, max, stretchpara_K, stretchpara_C);
    upStretchValue = true;
}

CyMedia::DemosaicingMethod CyMediaDisViewBckDraw::Demosaic() {
    return mDemosaicMethod;
}

void CyMediaDisViewBckDraw::setDemosaic(CyMedia::DemosaicingMethod method) {
    mDemosaicMethod = method;
}

CyMedia::YUVTransMethod CyMediaDisViewBckDraw::yuvMethod() {
    return m_yuv_trans_method;
}

void CyMediaDisViewBckDraw::setYUVTMethod(CyMedia::YUVTransMethod method) {
    m_yuv_trans_method = method;
}

double CyMediaDisViewBckDraw::flushFps() const {
    if (useTrueDataFps) return TextureFps;
    else return DisFps;
}

bool CyMediaDisViewBckDraw::isTrueDataFps() const {
    return useTrueDataFps;
}

void CyMediaDisViewBckDraw::setTrueDataFps(bool flag) {
    useTrueDataFps = flag;
}

const QString CyMediaDisViewBckDraw::colorMapPath() const {
    return qApp->applicationDirPath() + QString("/colorMap/");
}

const QString CyMediaDisViewBckDraw::colorMapIconPath(int index) const {
    if (index >= m_ColorMapList.size()) return QString();
    return QString("%1png/%2.png").arg(colorMapPath()).arg(m_ColorMapList[index]);
}

const QString CyMediaDisViewBckDraw::colorMapIconPath(const QString& name) const {
    return QString("%1png/%2.png").arg(colorMapPath()).arg(name);
}

QStringList CyMediaDisViewBckDraw::ColorMapList() const {
    return m_ColorMapList;
}

qint32 CyMediaDisViewBckDraw::colorMapIndex() const {
    return m_ColorMapIndex;
}

QString CyMediaDisViewBckDraw::colorMapName() const {
    return m_ColorMapName;
}

bool CyMediaDisViewBckDraw::setColorMap(qint32 index) {
    if (index == m_ColorMapIndex)
        return true;
    if (index < 0 || index >= m_ColorMapList.size()) {
        CyMediaLog::instance().log_printf_Warning(
            "[ColorMap] invalid index %d (available=%d)", index, m_ColorMapList.size());
        return false;
    }
    //除默认None外读取CM文件
    if (index > 0) {
        if (!m_ColorMapData) {
            CyMediaLog::instance().log_printf_Error(
                "[ColorMap] buffer is not allocated");
            return false;
        }
        QString transCMFileName = QString("%1/%2.cm").arg(m_ColorMapDirPath).arg(m_ColorMapList[index]);
        QFile cmFile(transCMFileName);
        if (false == cmFile.open(QIODevice::ReadOnly)) {
            CyMediaLog::instance().log_printf_Error(
                "[ColorMap] cannot open file: %s", transCMFileName.toUtf8().constData());
            return false;
        }
        auto readCode = cmFile.readAll();
        cmFile.close();
        if (readCode.size() != m_ColorMapFileSize) {
            CyMediaLog::instance().log_printf_Error(
                "[ColorMap] invalid file size: %s (%lld bytes, expected %d)",
                transCMFileName.toUtf8().constData(),
                static_cast<long long>(readCode.size()), m_ColorMapFileSize);
            return false;
        }
        // [R0..R255][G0..G255][B0..B255] -> 交错 RGBA，供 RGB 一条采样指令取出。
        const quint8* src = reinterpret_cast<const quint8*>(readCode.constData());
        const int entries = m_ColorMapFileSize / 3;
        for (int i = 0; i < entries; ++i) {
            m_ColorMapData[i * 4 + 0] = src[i];
            m_ColorMapData[i * 4 + 1] = src[entries + i];
            m_ColorMapData[i * 4 + 2] = src[entries * 2 + i];
            m_ColorMapData[i * 4 + 3] = 255;
        }
    }
    m_ColorMapIndex = index;
    m_ColorMapName = m_ColorMapList[index];
    bColorMapChange = true;
    CyMediaLog::instance().log_printf_Debug(
        "[ColorMap] selected index=%d name=%s", index, m_ColorMapName.toUtf8().constData());
    return true;
}

bool CyMediaDisViewBckDraw::setColorMap(const QString& mapName) {
    auto index = m_ColorMapList.indexOf(mapName);
    if (index == -1) {
        CyMediaLog::instance().log_printf_Warning(
            "[ColorMap] name not found: %s", mapName.toUtf8().constData());
        return false;
    }
    return setColorMap(index);
}
