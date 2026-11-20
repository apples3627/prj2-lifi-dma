"""Bounded wire aggregation and evidence-preserving experiment reports."""

from __future__ import annotations
import csv, html, json, math, struct, time
from collections import deque
from datetime import datetime
from pathlib import Path
from zoneinfo import ZoneInfo
import numpy as np
from .protocol import (
    Frame,
    HELLO,
    WAVE,
    FFT,
    METRICS,
    ERROR,
    RX_CANDIDATE,
    REAR_STATE,
    parse_rear_state,
    parse_speed_payload,
    TX_REFERENCE,
    RX_STATUS,
    RX_ERROR_TEXT,
    parse_metrics,
    parse_rx_status,
)


def comparison_groups(measured, all_rows, field):
    """Dots are snapshots; bars pool final counters, never average ratios."""

    def label(row):
        return f"N{row['node_id']} {'D' if row['mode'] else 'I'} R{row['rate_id']}"

    selected = all_rows if field == "jitter_std_ns" else measured
    dots = {}
    for row in selected:
        if row.get(field) is not None:
            dots.setdefault(label(row), []).append(row[field])
    if field == "cpu_busy_estimate_pct":
        return {name: (float(np.mean(values)), values) for name, values in dots.items()}
    if field == "jitter_std_ns":
        groups = {}
        for row in selected:
            if row.get(field) is not None:
                groups.setdefault(label(row), []).append(row)
        result = {}
        for name, rows in groups.items():
            n = sum(r["capture_n"] for r in rows)
            mean = sum(r["capture_sum_error"] for r in rows) / n
            variance = sum(r["capture_sum_error_sq"] for r in rows) / n - mean * mean
            result[name] = (
                math.sqrt(max(0, variance)) * 1e9 / rows[0]["core_hz"],
                dots[name],
            )
        return result
    # The post-STOP tail row includes the last frame deadline. Fall back to
    # the last measurement row if a partial report has no completed tail.
    candidates = list(measured)
    if field in ("ber", "wireless_drop_pct"):
        candidates += [r for r in all_rows if r.get("phase") == "tail"]
    final = {}
    for row in candidates:
        if row.get(field) is None:
            continue
        key = (row["run_id"], row["node_id"], row["trial"], row["epoch"])
        if key not in final or row["received_s"] >= final[key]["received_s"]:
            final[key] = row
    pooled = {}
    for row in final.values():
        if field == "ber":
            numerator, denominator, scale = row["error_bits"], row["compared_bits"], 1
        elif field == "wireless_drop_pct":
            numerator, denominator, scale = (
                row["missing_frames"],
                row["confirmed_optical_tx"],
                100,
            )
        elif field == "acquisition_drop_pct":
            numerator = row["expected_samples"] - row["retrieved_samples"]
            denominator, scale = row["expected_samples"], 100
        else:
            numerator = row["retrieved_samples"] - row["consumed_samples"]
            denominator, scale = row["retrieved_samples"], 100
        name = label(row)
        n, d = pooled.get(name, (0, 0))
        pooled[name] = n + numerator, d + denominator
    return {
        name: (scale * n / d, dots.get(name, []))
        for name, (n, d) in pooled.items()
        if d
    }


class CaptureAssembler:
    def __init__(self, timeout=2.0):
        self.timeout = timeout
        self.pending = {}
        self.completed = {}
        self.expired = 0

    def add(self, f, now):
        for mapping in (self.pending, self.completed):
            for key, item in list(mapping.items()):
                stamp = item[0] if mapping is self.pending else item
                if now - stamp > self.timeout:
                    del mapping[key]
                    if mapping is self.pending:
                        self.expired += 1
        d = f.data
        if f.type == WAVE:
            if len(d) < 18:
                return None
            cid, first, fs, total, offset, count, fmt = struct.unpack_from(
                "<IIIHHBB", d
            )
            prefix = 18
            bins = total
            scale = 0
            name = "wave"
            if total != 256 or count > 43:
                return None
        elif f.type == FFT:
            if len(d) < 16:
                return None
            cid, fs, total, offset, count, fmt, scale = struct.unpack_from(
                "<IIHHBBH", d
            )
            prefix = 16
            bins = 129
            first = 0
            name = "fft"
            if total != 256 or count > 44 or scale > 30:
                return None
        else:
            return None
        if (
            not fs
            or not count
            or fmt
            or offset + count > bins
            or len(d) != prefix + 2 * count
        ):
            return None
        key = (f.run, f.epoch, f.source, f.type, cid)
        if key in self.completed:
            return None
        signature = (fs, total, scale, first)
        if key not in self.pending:
            if len(self.pending) >= 64:
                del self.pending[next(iter(self.pending))]
                self.expired += 1
            self.pending[key] = (now, {}, signature)
        stamp, parts, original = self.pending[key]
        if signature != original:
            del self.pending[key]
            self.expired += 1
            return None
        for j, value in enumerate(struct.unpack_from(f"<{count}H", d, prefix)):
            idx = offset + j
            if idx in parts and parts[idx] != value:
                del self.pending[key]
                self.expired += 1
                return None
            parts[idx] = value
        if len(parts) != bins:
            return None
        del self.pending[key]
        self.completed[key] = now
        return (
            name,
            np.array([parts[i] for i in range(bins)], dtype=float) / (2**scale),
            {"fs": fs, "first": first, "run": f.run, "epoch": f.epoch, "id": cid},
        )


class MetricsStore:
    def __init__(self):
        self.fragments = {}
        self.windows = []
        self.latest = {}
        self.latest_diagnostic = {}
        self.incomplete = 0
        self.invalid = 0
        self.trimmed = 0

    def add(self, f, now, phase, rate, trial):
        p = parse_metrics(f.data)
        if p["node_id"] != f.source or p["mode"] != bool(f.flags & 1):
            raise ValueError("metrics source/mode mismatch")
        for key, (stamp, _) in list(self.fragments.items()):
            if now - stamp > 3:
                del self.fragments[key]
                self.incomplete += 1
        key = (f.run, f.epoch, f.source, p["window_id"])
        if len(self.fragments) >= 128:
            del self.fragments[next(iter(self.fragments))]
            self.incomplete += 1
        if key not in self.fragments:
            self.fragments[key] = (now, {})
        pieces = self.fragments[key][1]
        part = {
            **p,
            "phase": "diagnostic" if f.flags & 2 else phase,
            "rate_id": rate,
            "trial": trial,
        }
        pieces[p["fragment"]] = part
        if len(pieces) != 2:
            return None
        del self.fragments[key]
        a, b = pieces[0], pieces[1]
        if any(a[k] != b[k] for k in ("mode", "phase", "rate_id", "trial")):
            self.invalid += 1
            return None
        m = {
            **a,
            **b,
            "run_id": f.run,
            "epoch": f.epoch,
            "received_s": now,
            "mode_name": "DMA" if p["mode"] else "IRQ",
        }
        flags = m["validity_flags"]
        capacity = m["baseline_loops"] * m["elapsed_cycles"]
        used = m["idle_loops"] * m["baseline_cycles"]
        cpu_valid = bool(
            flags & 1
            and flags & 16
            and capacity
            and m["baseline_cycles"]
            and used <= capacity
        )
        m["cpu_busy_estimate_pct"] = (
            (1000 - used * 1000 // capacity) / 10 if cpu_valid else None
        )
        e, r, c = m["expected_samples"], m["retrieved_samples"], m["consumed_samples"]
        sample_valid = bool(flags & 2 and c <= r <= e)
        m["acquisition_drop_pct"] = 100 * (e - r) / e if sample_valid and e else None
        m["consumer_drop_pct"] = 100 * (r - c) / r if sample_valid and r else None
        m["sample_count_valid"] = sample_valid
        valid_ber = bool(
            flags & 8 and f.source == 3 and m["error_bits"] <= m["compared_bits"]
        )
        bits = m["compared_bits"]
        m["ber"] = m["error_bits"] / bits if valid_ber and bits else None
        m["ber_95_upper"] = (
            min(1, 3 / bits) if valid_ber and bits and m["error_bits"] == 0 else None
        )
        m["coverage"] = (
            m["aligned_frames"] / m["confirmed_optical_tx"]
            if valid_ber
            and m["confirmed_optical_tx"]
            and m["aligned_frames"] <= m["confirmed_optical_tx"]
            else None
        )
        m["wireless_drop_pct"] = (
            100 * m["missing_frames"] / m["confirmed_optical_tx"]
            if valid_ber and m["confirmed_optical_tx"]
            else None
        )
        m["snr_db"] = m["snr_mdb"] / 1000 if m["snr_valid"] else None
        n = m["capture_n"]
        jvalid = bool(
            flags & 4 and n >= 2 and not m["overcapture_events"] and m["core_hz"]
        )
        for key in ("jitter_mean_ns", "jitter_std_ns", "jitter_pp_ns"):
            m[key] = None
        if jvalid:
            avg = m["capture_sum_error"] / n
            scale = 1e9 / m["core_hz"]
            var = m["capture_sum_error_sq"] / n - avg * avg
            if var >= -1e-8:
                m.update(
                    jitter_mean_ns=avg * scale,
                    jitter_std_ns=math.sqrt(max(0, var)) * scale,
                    jitter_pp_ns=(m["capture_max_error"] - m["capture_min_error"])
                    * scale,
                )
        self.windows.append(m)
        if f.flags & 2:
            self.latest_diagnostic[f.source] = m
        else:
            self.latest[f.source] = m
        if len(self.windows) > 20000:
            self.windows.pop(0)
            self.trimmed += 1
        return m


class AppState:
    def __init__(self, run_id, simulated=False):
        self.run_id = run_id
        self.simulated = simulated
        self.metrics = MetricsStore()
        self.preview_metrics = MetricsStore()
        self.captures = CaptureAssembler()
        self.hellos = {}
        self.last_frame = {}
        self.last_optical_ok = None
        self.last_tx_reference = None
        self.speed = None  # (pct, adc, stop, seq, t, speed_x10, brake_x10) from #2 RX
        self.tx_speed = None  # same layout, from the #1 wired TX_REFERENCE
        self.rear_state = None
        self.received_message = None
        self.rx_status = {}
        self.rx_events = deque(maxlen=100)
        self.link_log = {k: deque(maxlen=60) for k in ("1tx", "2rx")}
        self.wave = None
        self.fft = None
        self.payload = None
        self.errors = []
        self.mode = 1
        self.rate = 2  # boards start at High (4 kbit/s)
        self.amc = False
        self.phase = "startup"
        self.trial = -1
        self.context = {}
        self.last_report = None

    def ingest(self, f, now, *, preview=False):
        if f.source in (1, 2, 3, 4):
            self.last_frame[f.source] = now
        if f.type == HELLO and len(f.data) == 12:
            boot, version, caps, clock = struct.unpack("<IHHI", f.data)
            if f.source in (1, 2, 3, 4) and version == 1:
                self.hellos[f.source] = dict(
                    boot_id=boot,
                    version=version,
                    capabilities=caps,
                    clock_hz=clock,
                    seen=now,
                )
            return
        # Display incoming captures before a session is negotiated. Keep
        # experiment counters and control state tied to the negotiated run.
        if f.run != self.run_id and not (
            preview and f.type in (WAVE, FFT, RX_CANDIDATE, METRICS, TX_REFERENCE, RX_STATUS, REAR_STATE)
        ):
            return
        if f.type == RX_STATUS:
            self._ingest_rx_status(f, now)
            return
        if f.type == REAR_STATE and f.source == 2:
            try:
                st = parse_rear_state(f.data)
            except ValueError:
                return
            st["received_s"] = now
            self.rear_state = st
            return
        if f.type == TX_REFERENCE and f.source == 1 and len(f.data) == 22:
            self._log_link("1tx", f.data, now, None)
            if f.data[4] <= 2 and f.data[5] == 16 and max(struct.unpack_from("<HH", f.data, 6)) <= 4095:
                try:
                    sp = parse_speed_payload(f.data[6:22])
                except ValueError:
                    sp = None
                if sp and sp["is_speed"]:
                    self.tx_speed = (
                        sp["speed_pct"],
                        sp["slider_adc"],
                        sp["front_stop"],
                        struct.unpack_from("<I", f.data)[0],
                        now,
                        sp["speed_x10"],
                        sp["brake_x10"],
                    )
        if f.type == RX_CANDIDATE and f.source == 2 and len(f.data) == 36:
            self._log_link("2rx", f.data, now, struct.unpack_from("<H", f.data, 16)[0])
        if (
            f.type == TX_REFERENCE
            and f.source == 1
            and len(f.data) == 22
            and f.data[4] <= 2
        ):
            self.rate = f.data[4]
            self.last_tx_reference = (struct.unpack_from("<I", f.data)[0], now)
            return
        if f.type == RX_CANDIDATE and f.source == 2 and len(f.data) == 36:
            status = struct.unpack_from("<H", f.data, 16)[0]
            sensors = struct.unpack("<HHHhHHI", f.data[19:35])
            if f.source == 2 and status & 4:
                self.last_optical_ok = now
                if not status & 16 and f.data[18] == 16 and max(sensors[:2]) <= 4095:
                    if sensors[4] & 0x2000:
                        seq = struct.unpack_from("<I", f.data, 4)[0]
                        has = bool(sensors[4] & 0x8000)
                        self.speed = (
                            sensors[1],
                            sensors[0],
                            bool(sensors[4] & 0x4000),
                            seq,
                            now,
                            (sensors[3] & 0xFFFF) if has else sensors[1] * 10,
                            sensors[2] if has else None,
                        )
                    code = (sensors[4] >> 8) & 7
                    if 1 <= code <= 5:
                        seq = struct.unpack_from("<I", f.data, 4)[0]
                        self.received_message = (code, seq, now)
            self.payload = {
                "seq": struct.unpack_from("<I", f.data, 4)[0],
                "status": status,
                "raw": f.data[19:35].hex(),
                "sensors": sensors,
            }
            return
        if f.type == METRICS:
            if preview:
                return self.preview_metrics.add(f, now, "live", self.rate, -1)
            return self.metrics.add(f, now, self.phase, self.rate, self.trial)
        if f.type in (WAVE, FFT):
            result = self.captures.add(f, now)
            if result:
                if result[0] == "wave":
                    result[2]["received_s"] = now
                    self.wave = result
                else:
                    self.fft = result
        elif f.type == ERROR:
            self.errors.append(f"Node{f.source}: {f.data.hex()}")
            self.errors = self.errors[-200:]

    def _log_link(self, key, data, now, status):
        entry = {"time": now, "seq": struct.unpack_from("<I", data, 4 if status is not None else 0)[0]}
        if status is None:
            entry["hex"] = data[6:22].hex(" ")
            entry["rate"] = data[4]
        else:
            entry["hex"] = data[19:35].hex(" ")
            entry.update(
                status=status,
                crc_ok=bool(status & 4),
                header_ok=bool(status & 1),
                inverted=bool(status & 8),
                prbs=bool(status & 16),
                match=None,
                stop=None,
            )
        self.link_log[key].append(entry)

    def _ingest_rx_status(self, f, now):
        try:
            st = parse_rx_status(f.data)
        except ValueError:
            return
        node = st["node"]
        old = self.rx_status.get(node)
        st["received_s"] = now
        self.rx_status[node] = st
        if old is None or old["code"] != st["code"]:
            self.rx_events.append(
                {"time": now, "node": node, "code": st["code"], "text": RX_ERROR_TEXT.get(st["code"], st["code_text"])}
            )

    def save_report(self, root="reports", status="partial"):
        stamp = datetime.now(ZoneInfo("Asia/Seoul")).strftime("%Y%m%d-%H%M%S-%f")
        folder = Path(root) / f"{self.run_id}-{stamp}"
        folder.mkdir(parents=True, exist_ok=False)
        rows = list(self.metrics.windows)
        manifest = {
            "run_id": self.run_id,
            "created_kst": stamp,
            "status": status,
            "source": "SIMULATED / SYNTHETIC" if self.simulated else "SERIAL HARDWARE",
            "hello_nodes": self.hellos,
            "errors": self.errors,
            "incomplete_metrics": self.metrics.incomplete + len(self.metrics.fragments),
            "incomplete_captures": self.captures.expired + len(self.captures.pending),
            "history_trimmed": self.metrics.trimmed,
            "notes": [
                "ADC and BER counters are cumulative within each epoch.",
                "CPU is idle-loop throughput estimate.",
                "Trigger interval jitter is a separate diagnostic, not ADC aperture jitter.",
                "Missing data remain N/A.",
            ],
            **self.context,
        }
        (folder / "manifest.json").write_text(
            json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf8"
        )

        def write(name, selected, fields=None):
            fields = (
                fields or sorted(set().union(*(x.keys() for x in selected)))
                if selected
                else (fields or ["run_id", "node_id", "epoch", "phase"])
            )
            with (folder / name).open("w", newline="", encoding="utf8") as stream:
                writer = csv.DictWriter(
                    stream, fieldnames=fields, extrasaction="ignore"
                )
                writer.writeheader()
                writer.writerows(selected)

        write("windows.csv", rows)
        write("diagnostics.csv", [r for r in rows if r["phase"] == "diagnostic"])
        write("optical_summary.csv", [r for r in rows if r["node_id"] == 3])
        measured = [r for r in rows if r["phase"] == "measurement"]
        if self.simulated and not measured:
            measured = rows
        self._plot(folder / "comparison.png", measured)

        def cell(x):
            return (
                "N/A"
                if x is None
                else html.escape(str(round(x, 6) if isinstance(x, float) else x))
            )

        table = "".join(
            "<tr>"
            + "".join(
                f"<td>{cell(r.get(k))}</td>"
                for k in (
                    "node_id",
                    "mode_name",
                    "rate_id",
                    "phase",
                    "cpu_busy_estimate_pct",
                    "ber",
                    "compared_bits",
                    "wireless_drop_pct",
                )
            )
            + "</tr>"
            for r in rows
        )
        (folder / "report.html").write_text(
            f"""<!doctype html><html lang="ko"><meta charset="utf-8"><title>PRJ2 report</title>
<style>body{{font:15px system-ui;margin:32px;background:#f7fafc;color:#172b40}}img{{max-width:100%}}td,th{{padding:7px;border-bottom:1px solid #ccc}}table{{border-collapse:collapse}}.tag{{font-size:20px;font-weight:bold}}</style>
<h1>PRJ2 DMA / IRQ comparison</h1><p class="tag">{manifest["source"]} · {html.escape(status)}</p><p>실측이 없는 항목은 N/A. CPU 비교 그래프는 measurement 구간만 사용합니다. 지터는 트리거 간격 진단입니다.</p><img src="comparison.png"><p>설정·오류·무효/누락 정보: manifest.json, 전체 데이터: windows.csv</p><table><tr><th>Node</th><th>Mode</th><th>Rate</th><th>Phase</th><th>CPU %</th><th>BER</th><th>Bits</th><th>Wireless drop %</th></tr>{table}</table></html>""",
            encoding="utf8",
        )
        self.last_report = folder
        return folder

    def _plot(self, path, rows):
        import matplotlib

        matplotlib.use("Agg")
        import matplotlib.pyplot as plt

        fig, axes = plt.subplots(2, 3, figsize=(15, 9))
        fields = [
            "cpu_busy_estimate_pct",
            "ber",
            "wireless_drop_pct",
            "acquisition_drop_pct",
            "consumer_drop_pct",
            "jitter_std_ns",
        ]
        titles = [
            "CPU busy estimate (%)",
            "BER (aligned payload bits)",
            "Wireless missing frames (%)",
            "Acquisition missing (%)",
            "Consumer missing (%)",
            "Trigger period std (ns, diagnostic)",
        ]
        for ax, field, title in zip(axes.flat, fields, titles):
            groups = comparison_groups(rows, self.metrics.windows, field)
            for i, (label, (summary, vals)) in enumerate(groups.items()):
                ax.bar(
                    i,
                    summary,
                    color="#3a91c6" if " D " in label else "#e49e38",
                    alpha=0.65,
                )
                ax.scatter([i] * len(vals), vals, s=8, color="#223")
                ax.set_xticks(range(len(groups)), list(groups), rotation=60, fontsize=7)
            if not groups:
                ax.text(
                    0.5, 0.5, "N/A: no valid data", ha="center", transform=ax.transAxes
                )
            ax.set_title(title)
            ax.grid(axis="y", alpha=0.2)
        fig.suptitle(
            "SIMULATED / SYNTHETIC — not hardware measurements"
            if self.simulated
            else "PRJ2 measured windows"
        )
        fig.tight_layout()
        fig.savefig(path, dpi=140)
        plt.close(fig)
