# Hatanaka compression tools (RNXCMP)

LOKI (`loki_gnss`, `RinexObsParser`) needs `CRX2RNX` to read Hatanaka-compressed
RINEX observation files (`*.crx`, `*.crx.gz`).

The binaries are NOT stored in the repository. Download them from the author's page:

    https://terras.gsi.go.jp/ja/crx2rnx.html

Copy the executables for your platform into this directory:

    tools/hatanaka/CRX2RNX        (Linux / macOS)
    tools/hatanaka/CRX2RNX.exe    (Windows)
    tools/hatanaka/RNX2CRX[.exe]  (optional, compression)

The path is configured in `config/gnss.json`, key `gnss.crx2rnx_path`
(default `tools/hatanaka/CRX2RNX`, relative to the working directory).
