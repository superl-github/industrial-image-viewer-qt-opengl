# 项目持久记忆 Project Memory

> 本文件由 dsh-memoir 插件维护：记录本项目历次会话的工作归纳、经验教训与行动指南，
> 作为未来 AGENTS 接手本项目时的行动指南；它是人类可读的投影，不是 system prompt 的完整注入内容。
> 新会话只注入有界的 Hot Memory，完整历史通过 memoir_read 按需检索。

## 经验教训 Lessons Learned

- [2026-12-29 12:36] [经验教训] QOpenGLTexture 包装对象必须在持久上下文创建，否则关闭视图时崩溃 — CyMedia（Qt 5.14.2）踩坑：QOpenGLTexture 在 create() 时缓存 QOpenGLContext*，destroy()/析构内部通过 QOpenGLContext::areSharing() 访问它，因此创建该包装对象的 QOpenGLContext 必须存活到 destroy()。原实现 glTextureU/glTextureV 在上传线程共享上下文（CyMediaDisImagePresenter::m_uploadCtx）里延迟创建；停止采集时 releaseUploadContext() 先 delete 该上下文，关闭视图时 CyMediaDisViewBckDraw::clearGL() 再 destroy()，Qt5Gui 访问已释放 context 崩溃（读取 0xFFFFFFFFFFFFFFFF）。修复：CyMediaDisViewBckDraw::initTexture() 在主上下文统一创建三个 QOpenGLTexture（glTexture/glTextureU/glTextureV），initTextureOne() 只在上传线程用 textureId() + 裸 GL 分配/上传，clearGL() 统一 destroy+delete 并加空指针和 makeCurrent 失败保护。验证方式：独立 Qt 驱动上传 I420/NV12/YV12 帧后同线程 releaseUploadContext 再主线程 delete view，修复后 4 轮 16 帧全部通过、exit 0。

## 行动指南 Action Guide

- [2026-12-29 13:32] [行动指南] 本机 Git 仅在 VS2026 内，GitHub 推送需补齐凭据 — 环境约束：PATH 中没有 git，可用 VS2026 自带 `C:\Program Files\Microsoft Visual Studio\18\Professional\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd\git.exe`。重装系统后仓库 .git/config 曾残留失效的本地 credential.helper（指向不存在的 `C:\Program Files\Git\mingw64\libexec\git-core\git-credential-wincred`）；已用 `git config --local --unset-all credential.helper` 移除，本地仅保留 `credential.username = superl-github`，现生效的是 VS 自带 Git 的系统级 gitconfig 中的 `credential.helper = manager`（Git Credential Manager 2.9.1），无需再手动加 -c 覆盖。匿名 `git ls-remote` 正常（代理配置可用）；推送需认证，设置 GCM_INTERACTIVE=true 会打开 Edge 走 GitHub OAuth，由用户完成授权。注意：VS2026 打开/编译会顺带改动 CyMediaSupport.vcxproj、CyMediaSupport.vcxproj.filters、CyMediaView.vcxproj（仅文件尾换行与过滤器条目等无关变化），提交时只暂存实际源码，排除 .codegraph/ 与 PROJECT_MEMORY.md。进度：渲染修复已提交为 e2f667e2cbd429d3007040f37855e9b365f80cac（分支 refactor/view-only），用户完成 OAuth 后已推送成功，`git ls-remote origin refs/heads/refactor/view-only` 确认远端指向该提交；后续无需重推。
