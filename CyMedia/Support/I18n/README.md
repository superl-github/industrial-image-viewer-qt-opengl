# CyMediaSupport 翻译维护

`CyMediaSupport` 统一持有主库的翻译清单与编译结果：

- `CyMedia_zh_CN.ts` / `CyMedia_en_US.ts`：主库所有模块共用的翻译源文件；
- `CyMedia_zh_CN.qm` / `CyMedia_en_US.qm`：由 `.ts` 编译得到的运行时资源；
- `update-translations.ps1`：唯一的主库翻译生成入口。

`.qm` 通过根目录的 `CyMedia.qrc` 编进 `CyMediaSupport`。资源别名仍为
`:/resources/translate/`，`CyMediaI18n` 的默认路径和宿主现有用法不变。运行时由
`CyMediaI18n` 安装一个 `QTranslator`，Annotation / Widgets / View 的 `tr()` 共用它。

## 为什么不能按项目单独执行 lupdate

Qt 的翻译条目以 `context + source` 为键；`Q_OBJECT` 类的 context 是完整类名，
包含命名空间。`CyMediaView`、`CyMediaAnnotation`、`CyMediaWidgets` 的类会进入不同的
context。只扫描其中一个模块，其他模块的条目就会被 `lupdate -no-obsolete` 删除。

所以清单虽然放在 Support，生成时必须一次扫描主库的全部源码目录：
`Calc`、`Image`、`Video`、`View`、`common`。以后新增使用 `tr()` 的目录，要同步加入
`update-translations.ps1` 的 `$sourceDirs` 和 `CyMediaSupport.vcxproj` 的
`CyMediaTranslationSource`。

## 更新翻译

在仓库根目录运行（路径按本机 Qt 安装调整）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass `
  -File CyMedia/Support/I18n/update-translations.ps1 `
  -QtBinDir C:/Qt/Qt5.14.2/5.14.2/msvc2017_64/bin
```

也可以使用 CMake 的显式目标：

```powershell
cmake --build build --target update_translations
```

在 Visual Studio 中，`CyMediaSupport` 仍是翻译资源的唯一工程所有者。选择
`CyMedia_zh_CN.ts` / `CyMedia_en_US.ts` 执行 Qt 的 lupdate / lrelease 操作时，
该工程会把完整主库源码列表交给 Qt VS Tools，不会只扫描 Support 自己。

脚本会先运行 `lupdate -no-obsolete -locations none`，再运行
`lrelease -nounfinished`。新增中文条目暂时没有译文时会给出警告，译文补齐后重新运行
脚本即可生成 `.qm`。`.ts` 与 `.qm` 都在本目录提交；请勿手工编辑二进制 `.qm`。

## context 注意事项

把类移到另一个命名空间会改变它的 context（例如
`CyDisDrawItem::BaseItem` → `CyMediaAnnotation::BaseItem`），旧译文不会自动匹配。
改名或移动类时需同步迁移 `.ts` 中对应 context；若希望以后不再受类名影响，可在模块内
改用固定 context 的显式翻译函数。
