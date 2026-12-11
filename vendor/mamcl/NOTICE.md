# vendor/mamcl — 许可与归属说明

`vendor/mamcl/` 存放第三方交付的「地震多属性智能分析」（MAMCL）程序包。构建系统把
ZIP 的 SHA-256 编进二进制（`cmake/extra-mamcl.cmake`），运行时先校验再解包到
AppDataLocation/external/mamcl；Python 依赖按同目录的 hash lock 安装。

| 项 | 值 |
|---|---|
| 归档 | `MAMCL_software_W04_v0.2.1_20260924.zip` |
| 归档 SHA-256 | `5650a172ce3054da17e9703c38822d85625843c9db4ce6d56b292017dfb8ce5a` |
| 内部版本 | W04_v0.2.1，构建日期 2026-09-24 |
| 交付形态 | Windows GUI 程序（`MAMCL_GUI.exe`）+ Python 侧 `seismicfacies` 源码 |
| 依赖清单 | `MAMCL_software_W04_v0.2.1_20260924.requirements.lock`（`uv pip compile --universal --generate-hashes`；pip 走 `--require-hashes`） |
| 许可 | **NOASSERTION：归档内没有任何许可/版权文本**（75 个 ZIP 条目已枚举，无 `LICENSE`/`COPYING`/`NOTICE`） |

## 分发纪律（#738 / #967）

1. **许可状态未定**：上游交付物未附许可文本，本仓库不代为拟定。未取得书面授权或许可前，
   MAMCL 不得进入正式外发产物。
2. `tools/check_release_licenses.py` 会阻断 `share/paleo/mamcl` 与
   `share/paleo-external/mamcl`；`PALEO_ALLOW_UNLICENSED=1` 只供内部诊断构建，不能作为正式发布依据。
3. 依赖清单可被复核，但**不等于许可授权**。Python 包的 PyPI 元数据快照在
   `vendor/licenses/mamcl/index.json`；该文件同时记录原始扫描错误的修正方法。

## Python 依赖风险摘要

`vendor/licenses/mamcl/index.json` 覆盖 lock 中 64 个包。多数包是 BSD/MIT/Apache/Python-PSF
类许可，但 CUDA/NVIDIA 运行时依赖含专有或元数据缺失条目，包括但不限于：

- `nvidia-cublas`、`nvidia-nvjitlink`：`LicenseRef-NVIDIA-Proprietary`
- `nvidia-cuda-cupti`、`nvidia-cuda-nvrtc`、`nvidia-cufft`、`nvidia-cufile`、`nvidia-curand`、
  `nvidia-cusolver`、`nvidia-cusparse`、`nvidia-nvtx`：PyPI 标记为 Other/Proprietary License
- `cuda-toolkit`、`nvidia-cuda-runtime`、`nvidia-cudnn-cu13`、`nvidia-nccl-cu13`、
  `nvidia-nvshmem-cu13`：`NOASSERTION`
- `nvidia-cusparselt-cu13`：`NVIDIA Proprietary Software`

因此不能把「PyTorch/scikit-learn 等多数依赖是开源许可」误写成整个运行时可自由再分发。
尤其是 AppImage 形式的 Python venv 会把上述 wheel 实际带入二进制产物；即便 MAMCL 本体将来
取得授权，NVIDIA/CUDA 部分仍须单独完成再分发审查或移除/替换。

## 补齐动作

向交付方索取书面许可（或确认内部授权范围）后，把许可全文或授权说明落到本目录
（建议 `LICENSE` 或授权 `NOTICE`），同步更新根 `NOTICE.md`、`docs/licensing.md`、
`cmake/extra-mamcl.cmake` 头注和发布闸门。未取得授权前，不得用本文件中的依赖分析替代
MAMCL 本体授权。
