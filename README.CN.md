# waywallen-display

<a href="README.md">English README</a> · <a href="README.RU.md">Русский README</a>

`waywallen` 壁纸守护进程的桌面集成层 —— 让 KDE Plasma、GNOME Shell 等  
Linux 桌面环境把 `waywallen` 的壁纸输出当作普通 surface 显示，通过 DMA-BUF  
零拷贝共享 GPU 资源。

## 已实现

- **协议客户端** —— C 库，与 daemon 走 `waywallen-display` v1 协议，接收
  DMA-BUF 帧 + acquire/release 同步 fence。
- **Qt 6 QML 插件**（`Waywallen.Display`）—— 在 Qt Quick 场景中即插即用的
  `WaywallenSurface` 组件。
- **gobject 插件** —— 通过 `waywallen-display` 构建 `GdkTexture` 的 helper。
- **KDE Plasma 壁纸扩展** —— 基于 QML 插件的 Plasma 6 kpackage。
- **GNOME Shell 扩展** —— 基于 gobject 插件的 Shell 48–51 扩展。
- **Wayland layer-shell 客户端** —— 面向暴露 `zwlr_layer_shell_v1` 的
  compositor 的独立壁纸客户端。

## 壁纸颜色

在 Waywallen 的壁纸详情中，打开布局选项下方的**壁纸颜色**。
Qt Quick 插件、GTK 显示组件、Wayland 和 X11 客户端都可以调整着色、色相、
饱和度、亮度和对比度，无需修改源缓冲区。对于已暂停的视频，
独立客户端会在收到下一帧时应用调整。

自定义客户端可以在连接前调用 `waywallen_display_set_color_transform_callback`。
将三行矩阵分别与预乘的 RGBA 向量做点积，将每个结果限制在 0 到输入
alpha 之间，并保留原始 alpha。空指针表示恢复原色。切换壁纸时，
保留上一帧的颜色，缓存解绑后收到的调整，供下次绑定使用。
未注册回调的客户端将继续接收原有的 v9 事件。

## 安装

预编译产物发布在
[GitHub releases 页面](https://github.com/waywallen/waywallen-display/releases)。

### KDE Plasma 扩展

从最新 release 下载 `waywallen-kde-<版本>-<架构>-embed.zip`，然后：

```sh
kpackagetool6 --type Plasma/Wallpaper -i waywallen-kde-<版本>-<架构>-embed.zip
# -u 升级，-r 卸载
```

> [!TIP]
> KDE Plasma 用户安装/升级 QML 插件后需要重启 shell 才会被识别：
>
> ```sh
> systemctl --user restart plasma-plasmashell.service
> ```

> [!TIP]
> 在 X11 会话（例如 Steam Deck）中，plasmashell 需要 EGL XCB 后端来导入壁纸的
> DMA-BUF。创建 systemd 用户配置
> `~/.config/systemd/user/plasma-plasmashell.service.d/override.conf`：
>
> ```ini
> [Service]
> Environment=QT_XCB_GL_INTEGRATION=xcb_egl
> ```
>
> 然后重新加载配置并重启：
>
> ```sh
> systemctl --user daemon-reload
> systemctl --user restart plasma-plasmashell.service
> ```

### GNOME Shell 扩展

GNOME Shell 48–51（Wayland，实测于 Shell 50 和 51）。
从最新 release 下载 `waywallen-gnome-<版本>-<架构>.zip`，然后：

```sh
gnome-extensions install --force waywallen-gnome-<版本>-<架构>.zip
gnome-extensions enable org.waywallen.gnome@waywallen.io
```

注销重新登录以加载。

### Wayland layer-shell 客户端

对于暴露 `zwlr_layer_shell_v1` 的 Wayland compositor（例如 Hyprland、Sway、
Niri），从最新 release 下载
`waywallen-layer-shell-<版本>-<架构>.tar.gz`，然后：

```sh
tar -xzf waywallen-layer-shell-<版本>-<架构>.tar.gz
install -Dm755 waywallen-layer-shell-<版本>-<架构>/waywallen-layer-shell ~/.local/bin/waywallen-layer-shell
cp -r waywallen-layer-shell-<版本>-<架构>/share ~/.local/
```

`share` 目录包含翻译文件。若需要本地化的命令行输出，请在移动二进制文件时一并保留。

```sh
waywallen-layer-shell
# 可选：
waywallen-layer-shell --socket "$XDG_RUNTIME_DIR/waywallen/display.sock"
```

> [!NOTE]  
> AppImage 版本的 waywallen 已经内置 waywallen-layer-shell。  
> waywallen 会负责管理它。

## 扩展

| 扩展 | 说明 |
|------------|----------|
| [kde](./extensions/kde) | Plasma 6 壁纸插件 |
| [gnome](./extensions/gnome) | GNOME Shell 48–51 扩展（Wayland） |
| layer-shell | Wayland `zwlr_layer_shell_v1` 客户端 |

## 从源码构建

见 [BUILD.md](./BUILD.md)。
