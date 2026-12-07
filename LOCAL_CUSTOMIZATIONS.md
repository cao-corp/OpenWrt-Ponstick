# Local Customizations Checklist (Peter-Pon Overlay Upgrade Guard)

本文档记录 `lantiq`（FALCON / MA5671A / G-010S-P）与 `prx300`（MaxLinear PRX126）两个分支相对上游 OpenWrt 与 Peter-Pon overlay 的全部本地定制项。

**每次合并新的 Peter-Pon overlay（如 r696 → r7xx）时，必须逐项核对以下清单，防止本地修改被覆盖！**

---

## 一、双分支共享定制（`lantiq` + `prx300`）

### 1. 版本号与编译日期（每次合并 overlay 必改）
- 文件：`package/gpon/omci-utils-ng/Makefile`
  - `PETERPON_LABEL ?= dev r696` → **每次升级 overlay 时同步递增修订号**（Web 界面显示 `Peter-Pon dev rXXX`）。
  - `PETERPON_IOP_VERSION := Final_v2021_12_28_c2 / $(shell date +%Y.%m.%d)` → 每次编译自动生成当天日期，不要改回写死日期。
  - 确保 `DEPENDS` 保留新 overlay 所需库（r696 起含 `+libuclient +libustream-mbedtls +libmbedtls +zlib`）。

### 2. Footstrap 主题定制（`package/luci-theme-footstrap`）
- **切勿让 feed 软链接遮蔽内置包**：若存在 `package/feeds/luci/luci-theme-footstrap`，必须删除，确保 OpenWrt 编译 `package/luci-theme-footstrap`。
- **侧边栏默认加宽 + 拖拽调宽**：
  - `styles/02-tokens.css`：`--fs-sidebar-w: calc(256px * var(--fs-density-box));`（上游默认 224px）。
  - `styles/theme/20-shell.css`：`:root[data-layout="sidebar"]:not([data-narrow]) .fs-sidebar` 保持 `position: relative;`。
  - `htdocs/luci-static/resources/fs-chrome.js`：`GEOM_DFLT.sidebarW = 256`，并在 `wireRail()` 末尾保留 `.fs-sidebar-resizer` 拖拽手柄（200..420px，`localStorage` key `fs.sidebarW`，双击重置）。
- **胶囊 / 开关滑块跟随主题圆角**：
  - `styles/02-tokens.css`：`--fs-radius-pill: calc(var(--fs-radius-base) * 16 / 12);`（上游默认 `999px`）。
  - `styles/theme/60-inputs.css`：`.cbi-checkbox > label[for]::after` 保持 `border-radius: calc(var(--fs-radius-base) * 8 / 12);`（上游默认 `50%`）。

### 3. `luci-app-gpon` 全页面与 SVG 圆角跟随主题（极易被 overlay 覆盖！）
- **SVG 圆角矩形**：
  - `package/luci-app-gpon/htdocs/luci-static/resources/tools/gpon_svg.js` 的 `el(tag, attrs, kids)` 中保留：
    ```js
    if (tag === 'rect' && attrs && +attrs.rx > 0)
        e.style.setProperty('rx', 'calc(var(--fs-radius-base, 12px) * ' + (+attrs.rx) + ' / 12)');
    ```
- **全部 JS 视图 / 工具内联 CSS 圆角**：
  - `package/luci-app-gpon/htdocs/luci-static/resources/{tools,view}/**/*.js` 中所有 `border-radius`（2~20px、999px、1em、.7em、.3em、`0 12px 12px 0`、`.gpa-switch input::after` 滑块）均须改为 `var(--fs-radius-base, 12px)` 或 `calc(var(--fs-radius-base, 12px) * N / 12)`（胶囊用 `16 / 12`，`.gpa-switch` 滑块用 `9 / 12`；仅状态圆点/spinner 的 `50%`、`0`、`1px` 细线和 `var(--pp-field-r, 4px)` 保持不变）。

### 4. 本地新增业务包与 LuCI 页面
- **独立包与视图**（merge 时不得误删）：
  - `package/gpon/tr069d` + `view/gpon/tr069.js`（TR-069 / ACS 心跳持久化、Ping/Traceroute 诊断、H.248 自动同步、IPv6/STUN、ONT 快速导入、`pon_alert` webhook、`uci.unset` 保护）。
  - `package/gpon/msd_lite` + `view/gpon/msd_lite.js`（替代 `udpxy` 的 IPTV 组播转发）。
  - `view/gpon/voip.js` + `h248-sipd`（H.248/Megaco 本地 SIP 桥、DHCP Option 60、静态 IPv4、`pon-voip` 支持 `swv<vid>` 网桥与静态 MGC 路由）。
  - `vlan-probe`（OMCI `router_vid` / 严格优先级队列识别 IPTV 与静默 VoIP VLAN、Option 60 DHCP 回退、复用 `pon_mgmt`、组播源 VLAN 检测）。
- **ACL 权限**（`package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json`）：
  - 保留 `pon_alert` UCI 读写权限（TR-069 页面）与 `tr069d`/`voip`/`msd_lite` 相关权限。
  - 保留 r696+ 新增的 `luci.gpon` write 方法（如 `profile_doc_put`）。

### 5. `omci-utils-ng` 本地定制特性
- **本地 ONT 预设模型**：
  - `package/gpon/omci-utils-ng/src/src/presets/models/huawei_hs8145x6.json`、`starnet_sg350.json` 及 `devices.d/` 对应文件（r696 起须符合 `oem-model-1` schema，通过 `lib_dist.py` 校验）。
- **扩展 VLAN / 组播 / N:1 能力**：
  - `gpon.onu.nto1_vlan`（N:1 VLAN 模式 + LuCI 选项）。
  - `host_vlans`、`mc_vlan` PCP、`igmp_version`、组播转认证 VLAN（`A[@P]:M` + 认证/VLAN 互斥提示）。
  - 物理 A0h EEPROM 读取与修复校验和存储。
- **中文翻译完整性**（`package/luci-app-gpon/po/zh_Hans/gpon.po`）：
  - 合并 overlay 后检查是否存在空 `msgstr ""`，补全新增界面文案（如 ONU 配置页头部说明）。

---

## 二、`lantiq`（FALCON / MA5671A / G-010S-P）专属定制

- **GPE N:1 VLAN 模式**：`gpon.onu.nto1_vlan` 通过 GPE VLAN mode ioctl 下发。
- **组播转认证 VLAN**：`A[@P]:M` + ME 309 DACL row 0。
- **G-010S-P 机型识别**：物理 EEPROM 型号识别与 `G-010S-P` model ID。
- **LCT 解耦与管理接口**：LCT 与 `omcid` 解耦、LCT VLAN 管理 UI、`mgmt_mac` 与 `host.<vid>` 虚拟网卡支持。
- **单核 FALCON 性能优化**：`config_onu.js` 延迟加载慢速 `omci.agent` RPC、`key_forms` 避免单核繁忙假超时。
- **ucode 补丁**：`ucode-2026.10.28` 已移除不兼容的旧 `123_ucode.patch`。

---

## 三、`prx300`（MaxLinear PRX126）专属定制

- **硬件与内核 / DTS**：
  - 专用 `bm_pool@40000000`（256 MiB）reserved-memory，CQM BM buffer pools 扩容（156 MiB / 55k bufs）与 PPv4 队列深度优化。
  - `eth0_0` / 数据 GEM / VLAN / 网桥 MTU 提升至 1982、GSWIP `MAC_FLEN` 2048、GEM `max_size` 4095（修复 1500B+VLAN IPoE 丢包）。
  - 下行 XGMAC4 帧尾 `+4B` PON FCS 修复；XGMAC2/XGMAC4 默认流控对齐原厂 PRX126/8311（`RX: on / TX: off`）。
  - U-Boot `bootdelay` 在启动与 sysupgrade 时保持为 `5`。
  - sysupgrade 中 UBI resize 前先卸载 overlay/ubifs。
- **PRX300 PON / OMCI / GSWIP 适配**：
  - XGS-PON GEM 加密（ME 268 attr 10）、独立单播 GEM 绑定独立 T-CONT、防止透明 `sw1` 劫持 `uvlan swu0`、广播 GEM 网桥重叠修复。
  - 网桥 IGMP snooping & MDB 卸载至 GSWIP 硬件；`gpon.onu.nto1_vlan` 共享 `swv<ovid>` 网桥。
  - PON FW GTC 状态（`0x2023`）、FEC 计数（`0x2081`）、GEM/ETH 计数接入 `onu` CLI、`omci_ngd` 与 `pon_watch`。
  - 光纤拔插卡 O1 自动恢复 PON SerDes/FW；`at24` PMD EEPROM 启动漏探自动 rebind；PLOAM 密码实时重载与 hex 解析；`pon0` MAC 地址可配置；`info()` 直接读取 PON FW SN/PLOAM 及 UCI 回退。
  - **r696+ 必查防崩溃项**：
    - `sfp_daemon.c`：`prx_apply_config()` 中 `sfp_cc_fix` 必须作用于完整 256B `img` 而非 64B `base[64]`（否则写偏移 95 踩栈导致 `omci_ngd` SIGBUS 崩溃）。
    - `ngd_live.h`：`NGD_LIVE_SLOW_COLS` 须 ≥ r696 列数 + PRX300 专属列（`soc.die1_c100`，当前 `68u`）。
    - `gpon_keys.h`：保留 PRX300 专属 key 与 `GKF_MCAST`。
    - `luci.gpon`：`slot_names()` 保留 PRX300 `bankA`/`bankB` 与 r696 `devs`。

---

## 四、合并 Overlay 后一键自检命令

在仓库根目录执行以下命令，应**全部通过且无告警**：

```bash
# 1. 版本号与编译日期
grep -E "PETERPON_LABEL|PETERPON_IOP_VERSION" package/gpon/omci-utils-ng/Makefile

# 2. 确认无 feed Footstrap 软链接遮蔽内置包
test ! -e package/feeds/luci/luci-theme-footstrap && echo "OK: no feed shadow" || echo "WARN: remove package/feeds/luci/luci-theme-footstrap"

# 3. Footstrap 侧栏宽度 + 拖拽手柄 + 胶囊/滑块圆角
grep -E "fs-sidebar-w:|fs-radius-pill:" package/luci-theme-footstrap/styles/02-tokens.css
grep -n "fs-radius-base.*8 / 12" package/luci-theme-footstrap/styles/theme/60-inputs.css
grep -n "fs-sidebar-resizer" package/luci-theme-footstrap/htdocs/luci-static/resources/fs-chrome.js

# 4. luci-app-gpon SVG rx 与 JS 硬编码圆角检查（应返回 0）
grep -n "fs-radius-base" package/luci-app-gpon/htdocs/luci-static/resources/tools/gpon_svg.js
echo "Hardcoded border-radius count (expect 0):"
grep -rn "border-radius" package/luci-app-gpon/htdocs/ \
  | grep -vE "50%|border-radius:0|border-radius:1px|var\(--pp-field-r|fs-radius-base" | wc -l

# 5. 检查 luci-app-gpon 是否残留未替换的 dom.content(（仅 pp_theme.js 自身允许）
grep -rn "dom\.content(" package/luci-app-gpon/htdocs/ | grep -v "pp_theme\.js" || echo "OK: no stray dom.content"

# 6. 检查 zh_Hans 翻译是否有空条目（应返回 0）
python3 -c "
import re
s = open('package/luci-app-gpon/po/zh_Hans/gpon.po').read()
entries = re.split(r'\n\n+', s)
empty = [e for e in entries if 'msgid \"' in e and 'msgstr \"\"' in e and not re.search(r'msgstr \"\"\n\"', e) and 'msgid \"\"\n' not in e]
print('Empty zh_Hans msgstr count (expect 0):', len(empty))
"
```
