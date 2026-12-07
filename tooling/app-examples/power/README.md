# 电源遥测探针

该 ABI 4 App 只申请 `AP01_CAP_POWER`，在 UI 执行器的启动和窗口重建回调中读取遥测及设备设置。集合诊断中的 App 健康状态会反映读取结果。探针不占用页面、端口或后台任务。

预建空的输出目录，再用正式打包器生成 `app.apx`。

```sh
python3 -B tooling/scripts/build-app.py \
  --app-config tooling/app-examples/power/build.json --out build/power-probe \
  --app-id power_probe --version 1.0.0 --capabilities 128 \
  --heap-bytes 0 --stack-bytes 256 --tool-prefix riscv-none-elf-
```

清单条目使用 `tasks=0`、`pages=0`，TCP/UDP 端口均为 0，可和用 ABI 4 构建的 `codex_status` 加入同一集合。
