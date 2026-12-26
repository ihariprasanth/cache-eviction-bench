"""Zero-dependency SVG chart generator + docs/data.js exporter for cache-eviction-bench v2.0.

Reads real CSV outputs from data/results/ and emits publication-grade dark-mode SVG charts
plus docs/data.js for the interactive GitHub Pages visualizer.
"""

from __future__ import annotations

import csv
import json
from html import escape
from pathlib import Path
from typing import Dict, List

ROOT = Path(__file__).resolve().parent.parent
RES_DIR = ROOT / "data" / "results"
OUT_CHARTS = ROOT / "docs" / "charts"
OUT_DATA_JS = ROOT / "docs" / "data.js"

POLICY_COLORS = {
    "FIFO": "#71717a",
    "LRU": "#f59e0b",
    "Clock": "#38bdf8",
    "2Q": "#a78bfa",
    "ARC": "#2dd4bf",
    "S3-FIFO": "#fb7185",
    "W-TinyLFU": "#34d399",
    "SIEVE": "#ef4444",
    "Belady_OPT": "#f4f4f5",
}

POLICY_ORDER = ["FIFO", "LRU", "Clock", "2Q", "ARC", "S3-FIFO", "W-TinyLFU", "SIEVE", "Belady_OPT"]


def read_csv(name: str) -> List[Dict[str, str]]:
    with open(RES_DIR / name, encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def svg_shell(w: int, h: int, title: str, subtitle: str, body: str) -> str:
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}" '
        f'style="background:#0c0c10;font-family:Inter,system-ui,-apple-system,Segoe UI,sans-serif;border-radius:12px">\n'
        f'  <rect x="0.5" y="0.5" width="{w-1}" height="{h-1}" rx="12" fill="#0c0c10" stroke="#27272a"/>\n'
        f'  <text x="32" y="34" fill="#f4f4f5" font-size="16" font-weight="700">{escape(title)}</text>\n'
        f'  <text x="32" y="53" fill="#a1a1aa" font-size="11.5">{escape(subtitle)}</text>\n'
        f'{body}\n'
        f'</svg>\n'
    )


def render_mrc_svg(rows: List[Dict[str, str]], trace_name: str, title: str, subtitle: str) -> str:
    w, h = 820, 420
    pad_l, pad_r, pad_t, pad_b = 64, 150, 78, 56
    pw, ph = w - pad_l - pad_r, h - pad_t - pad_b

    subset = [r for r in rows if r["trace"] == trace_name]
    caps = sorted({int(r["capacity"]) for r in subset})
    by_pol: Dict[str, List[Dict[str, str]]] = {}
    for r in subset:
        by_pol.setdefault(r["policy"], []).append(r)

    miss_vals = [float(r["mean_miss_ratio"]) for r in subset]
    y_min = max(0.0, min(miss_vals) - 0.04)
    y_max = min(1.0, max(miss_vals) + 0.04)
    if y_max - y_min < 0.1:
        y_min = max(0.0, y_min - 0.05)
        y_max = min(1.0, y_max + 0.05)

    def x_pos(cap: int) -> float:
        idx = caps.index(cap)
        return pad_l + (idx / max(1, len(caps) - 1)) * pw

    def y_pos(val: float) -> float:
        return pad_t + ph - ((val - y_min) / (y_max - y_min)) * ph

    parts: List[str] = []
    # Grid lines
    for i in range(6):
        yv = y_min + (y_max - y_min) * (i / 5.0)
        yy = y_pos(yv)
        parts.append(f'  <line x1="{pad_l}" y1="{yy:.1f}" x2="{pad_l+pw}" y2="{yy:.1f}" stroke="#27272a" stroke-dasharray="3,4"/>')
        parts.append(f'  <text x="{pad_l-10}" y="{yy+4:.1f}" fill="#a1a1aa" font-size="10.5" text-anchor="end">{yv:.2f}</text>')

    for cap in caps:
        xx = x_pos(cap)
        parts.append(f'  <line x1="{xx:.1f}" y1="{pad_t}" x2="{xx:.1f}" y2="{pad_t+ph}" stroke="#1f1f23"/>')
        parts.append(f'  <text x="{xx:.1f}" y="{pad_t+ph+20}" fill="#d4d4d8" font-size="11" text-anchor="middle">{cap}</text>')

    parts.append(f'  <text x="{pad_l+pw/2:.1f}" y="{h-16}" fill="#a1a1aa" font-size="11.5" text-anchor="middle">Cache Capacity (entries)</text>')
    parts.append(f'  <text x="18" y="{pad_t+ph/2:.1f}" fill="#a1a1aa" font-size="11.5" text-anchor="middle" transform="rotate(-90 18 {pad_t+ph/2:.1f})">Miss Ratio (lower is better)</text>')

    # Policy lines + 95% CI whiskers + legend
    lx, ly = pad_l + pw + 22, pad_t + 10
    for idx, pol in enumerate(POLICY_ORDER):
        pts = sorted(by_pol.get(pol, []), key=lambda r: int(r["capacity"]))
        if not pts:
            continue
        color = POLICY_COLORS.get(pol, "#a1a1aa")
        stroke_w = "2.8" if pol in ("SIEVE", "S3-FIFO", "Belady_OPT") else "1.8"
        dash = ' stroke-dasharray="6,4"' if pol == "Belady_OPT" else ""
        coords = " ".join(f"{x_pos(int(p['capacity'])):.1f},{y_pos(float(p['mean_miss_ratio'])):.1f}" for p in pts)
        parts.append(f'  <polyline fill="none" stroke="{color}" stroke-width="{stroke_w}"{dash} points="{coords}"/>')
        for p in pts:
            xx = x_pos(int(p["capacity"]))
            mv = float(p["mean_miss_ratio"])
            ci = float(p["ci95_hit_ratio"])
            yy = y_pos(mv)
            if ci > 0.0005:
                y1, y2 = y_pos(min(y_max, mv + ci)), y_pos(max(y_min, mv - ci))
                parts.append(f'  <line x1="{xx:.1f}" y1="{y1:.1f}" x2="{xx:.1f}" y2="{y2:.1f}" stroke="{color}" stroke-opacity="0.55" stroke-width="1.2"/>')
            r_sz = "3.8" if pol in ("SIEVE", "Belady_OPT") else "2.7"
            parts.append(f'  <circle cx="{xx:.1f}" cy="{yy:.1f}" r="{r_sz}" fill="{color}"/>')

        ly_row = ly + idx * 24
        parts.append(f'  <line x1="{lx}" y1="{ly_row}" x2="{lx+18}" y2="{ly_row}" stroke="{color}" stroke-width="{stroke_w}"{dash}/>')
        label = "Belady OPT" if pol == "Belady_OPT" else pol
        parts.append(f'  <text x="{lx+26}" y="{ly_row+4}" fill="#e4e4e7" font-size="11.5" font-weight="{"700" if pol in ("SIEVE","Belady_OPT") else "500"}">{escape(label)}</text>')

    return svg_shell(w, h, title, subtitle, "\n".join(parts))


def render_byte_vs_object_svg(rows: List[Dict[str, str]]) -> str:
    w, h = 820, 390
    pad_l, pad_r, pad_t, pad_b = 64, 34, 82, 58
    pw, ph = w - pad_l - pad_r, h - pad_t - pad_b
    budgets = sorted({int(r["capacity_kb"]) for r in rows})
    pols = ["FIFO", "LRU", "Clock", "SIEVE"]
    pol_colors = {"FIFO": "#71717a", "LRU": "#f59e0b", "Clock": "#38bdf8", "SIEVE": "#ef4444"}

    lookup = {(int(r["capacity_kb"]), r["policy"]): r for r in rows}
    y_max = 1.0
    parts: List[str] = []

    for i in range(6):
        yv = i / 5.0
        yy = pad_t + ph - yv * ph
        parts.append(f'  <line x1="{pad_l}" y1="{yy:.1f}" x2="{pad_l+pw}" y2="{yy:.1f}" stroke="#27272a" stroke-dasharray="3,4"/>')
        parts.append(f'  <text x="{pad_l-10}" y="{yy+4:.1f}" fill="#a1a1aa" font-size="10.5" text-anchor="end">{yv:.1f}</text>')

    group_w = pw / len(budgets)
    bar_w = (group_w - 28) / (len(pols) * 2)
    for gi, kb in enumerate(budgets):
        gx = pad_l + gi * group_w + 14
        for pi, pol in enumerate(pols):
            row = lookup.get((kb, pol))
            if not row:
                continue
            ohr = float(row["object_hit_ratio"])
            bhr = float(row["byte_hit_ratio"])
            bx = gx + pi * (bar_w * 2)
            col = pol_colors[pol]
            oh_h = (ohr / y_max) * ph
            bh_h = (bhr / y_max) * ph
            parts.append(f'  <rect x="{bx:.1f}" y="{pad_t+ph-oh_h:.1f}" width="{bar_w-1:.1f}" height="{oh_h:.1f}" fill="{col}" rx="2"/>')
            parts.append(f'  <rect x="{bx+bar_w:.1f}" y="{pad_t+ph-bh_h:.1f}" width="{bar_w-1:.1f}" height="{bh_h:.1f}" fill="{col}" fill-opacity="0.45" stroke="{col}" stroke-width="0.8" rx="2"/>')
        lbl = f"{kb//1024} MB" if kb >= 1024 else f"{kb} KB"
        parts.append(f'  <text x="{pad_l + gi*group_w + group_w/2:.1f}" y="{pad_t+ph+20}" fill="#d4d4d8" font-size="11" text-anchor="middle">{lbl}</text>')

    # Legend
    lx = pad_l
    for i, pol in enumerate(pols):
        xx = lx + i * 95
        parts.append(f'  <rect x="{xx}" y="62" width="11" height="11" fill="{pol_colors[pol]}" rx="2"/>')
        parts.append(f'  <text x="{xx+16}" y="72" fill="#e4e4e7" font-size="11">{pol}</text>')
    parts.append(f'  <rect x="{w-238}" y="62" width="11" height="11" fill="#e4e4e7" rx="2"/>')
    parts.append(f'  <text x="{w-222}" y="72" fill="#a1a1aa" font-size="10.5">Solid = Object HR</text>')
    parts.append(f'  <rect x="{w-122}" y="62" width="11" height="11" fill="#e4e4e7" fill-opacity="0.4" stroke="#e4e4e7" rx="2"/>')
    parts.append(f'  <text x="{w-106}" y="72" fill="#a1a1aa" font-size="10.5">Tint = Byte HR</text>')

    parts.append(f'  <text x="{pad_l+pw/2:.1f}" y="{h-16}" fill="#a1a1aa" font-size="11.5" text-anchor="middle">Byte Capacity Budget (CDN workload w/ 1 KB – 256 KB objects + TTL)</text>')
    parts.append(f'  <text x="18" y="{pad_t+ph/2:.1f}" fill="#a1a1aa" font-size="11.5" text-anchor="middle" transform="rotate(-90 18 {pad_t+ph/2:.1f})">Hit Ratio (higher is better)</text>')

    return svg_shell(w, h, "Variable Object Size & TTL: Object vs. Byte Hit Ratio", "Synthetic CDN Zipf(0.9) trace (30,000 requests, 400 objects, TTLs 150/500/1500/persistent)", "\n".join(parts))


def render_thread_svg(rows: List[Dict[str, str]]) -> str:
    w, h = 820, 390
    pols = ["FIFO", "LRU", "Clock", "SIEVE"]
    pol_colors = {"FIFO": "#71717a", "LRU": "#f59e0b", "Clock": "#38bdf8", "SIEVE": "#ef4444"}
    threads = sorted({int(r["threads"]) for r in rows})
    by_pol: Dict[str, List[Dict[str, str]]] = {}
    for r in rows:
        by_pol.setdefault(r["policy"], []).append(r)

    max_mops = max(float(r["ops_per_sec"]) / 1e6 for r in rows) * 1.15
    max_p99 = max(float(r["p99_us"]) for r in rows) * 1.15

    parts: List[str] = []
    # Two panels side-by-side
    panels = [
        (60, 340, "Throughput (M ops/sec, higher is better)", lambda r: float(r["ops_per_sec"]) / 1e6, max_mops),
        (456, 332, "p99 Latency (µs, lower is better)", lambda r: float(r["p99_us"]), max_p99),
    ]
    pt, ph = 92, 232

    # Shared top legend
    for i, pol in enumerate(pols):
        xx = 60 + i * 118
        lbl = "LRU (mutex)" if pol == "LRU" else f"{pol} (shared_mutex)"
        parts.append(f'  <line x1="{xx}" y1="70" x2="{xx+16}" y2="70" stroke="{pol_colors[pol]}" stroke-width="2.6"/>')
        parts.append(f'  <text x="{xx+22}" y="74" fill="#e4e4e7" font-size="10.8">{escape(lbl)}</text>')

    for px, pw, label, val_fn, y_max in panels:
        parts.append(f'  <text x="{px+pw/2:.1f}" y="{pt-8}" fill="#d4d4d8" font-size="11.5" font-weight="600" text-anchor="middle">{escape(label)}</text>')
        for i in range(5):
            yv = y_max * (i / 4.0)
            yy = pt + ph - (yv / y_max) * ph
            parts.append(f'  <line x1="{px}" y1="{yy:.1f}" x2="{px+pw}" y2="{yy:.1f}" stroke="#27272a" stroke-dasharray="3,4"/>')
            parts.append(f'  <text x="{px-8}" y="{yy+4:.1f}" fill="#a1a1aa" font-size="10" text-anchor="end">{yv:.2f}</text>')
        for t in threads:
            ti = threads.index(t)
            xx = px + (ti / max(1, len(threads) - 1)) * pw
            parts.append(f'  <text x="{xx:.1f}" y="{pt+ph+20}" fill="#d4d4d8" font-size="11" text-anchor="middle">{t}T</text>')
        parts.append(f'  <text x="{px+pw/2:.1f}" y="{h-16}" fill="#a1a1aa" font-size="11" text-anchor="middle">Worker Threads</text>')

        for pol in pols:
            pts = sorted(by_pol.get(pol, []), key=lambda r: int(r["threads"]))
            if not pts:
                continue
            coords = []
            for r in pts:
                ti = threads.index(int(r["threads"]))
                xx = px + (ti / max(1, len(threads) - 1)) * pw
                yy = pt + ph - (val_fn(r) / y_max) * ph
                coords.append(f"{xx:.1f},{yy:.1f}")
                parts.append(f'  <circle cx="{xx:.1f}" cy="{yy:.1f}" r="3.4" fill="{pol_colors[pol]}"/>')
            parts.append(f'  <polyline fill="none" stroke="{pol_colors[pol]}" stroke-width="2.3" points="{" ".join(coords)}"/>')

    return svg_shell(w, h, "Multi-Threaded Contention: Throughput & p99 Latency", "Shared cache (cap=128), Zipf(0.9) 50,000 ops/thread — LRU exclusive mutex vs. shared_mutex + atomic hit flags", "\n".join(parts))


def main() -> None:
    OUT_CHARTS.mkdir(parents=True, exist_ok=True)
    sweep = read_csv("sweep_summary.csv")
    byte_ttl = read_csv("byte_ttl_results.csv")
    threads = read_csv("thread_bench.csv")
    replay = read_csv("trace_replay.csv")

    (OUT_CHARTS / "mrc_zipf.svg").write_text(
        render_mrc_svg(sweep, "zipf_0.9", "Miss Ratio Curve — Zipf(0.9) Workload", "9 policies · 5 seeds (mean ± 95% CI) · 30,000 requests/seed · universe=500"),
        encoding="utf-8",
    )
    (OUT_CHARTS / "mrc_scan.svg").write_text(
        render_mrc_svg(sweep, "scan_polluted", "Miss Ratio Curve — Scan-Polluted Workload", "70% hot set (48 keys) + 30% sequential scan (800 keys) · 5 seeds (mean ± 95% CI)"),
        encoding="utf-8",
    )
    (OUT_CHARTS / "mrc_shift.svg").write_text(
        render_mrc_svg(sweep, "working_set_shift", "Miss Ratio Curve — Abrupt Working-Set Shift", "Uniform access across two disjoint 121-key phases · 5 seeds (mean ± 95% CI)"),
        encoding="utf-8",
    )
    (OUT_CHARTS / "byte_vs_object.svg").write_text(render_byte_vs_object_svg(byte_ttl), encoding="utf-8")
    (OUT_CHARTS / "throughput_p99.svg").write_text(render_thread_svg(threads), encoding="utf-8")

    payload = {
        "sweep": sweep,
        "byte_ttl": byte_ttl,
        "threads": threads,
        "replay": replay,
    }
    OUT_DATA_JS.write_text("window.BENCH_DATA = " + json.dumps(payload, indent=2) + ";\n", encoding="utf-8")
    print("Generated 5 SVG charts + docs/data.js successfully.")


if __name__ == "__main__":
    main()
