// A private line-delimited JSON protocol. All ticks are decimal strings to avoid
// rounding a 64-bit simulation time through Qt 5's double-precision JSON numbers.
use serde_json::{Value, json};
use std::io::{self, BufRead, Write};
use wellen::{Signal, SignalRef, simple};

fn value(signal: &Signal, idx: u32) -> String {
    let Some(at) = signal.get_offset(idx) else {
        return "?".into();
    };
    signal.get_value_at(&at, at.elements - 1).to_string()
}

// Inspect the original transitions around A, never the decimated display points.
// A complete cycle must have a known low before both rising edges.
fn local_cycle(signal: &Signal, times: &[u64], a: u64) -> Value {
    let changes = signal.time_indices();
    let split = changes.partition_point(|&k| times[k as usize] <= a);
    let mut best = None;
    for i in split.saturating_sub(5).max(1)..(split + 2).min(changes.len().saturating_sub(2)) {
        let at = |j: usize| times[changes[j] as usize];
        let (start, fall, end) = (at(i), at(i + 1), at(i + 2));
        if !(start < fall && fall < end) {
            continue;
        }
        if !["0", "1", "0", "1"]
            .iter()
            .enumerate()
            .all(|(offset, &bit)| value(signal, changes[i - 1 + offset]) == bit)
        {
            continue;
        }
        if start > a && i > 2 {
            continue;
        }
        if end <= a && i + 4 < changes.len() {
            continue;
        }
        best = Some(json!([
            start.to_string(),
            fall.to_string(),
            end.to_string()
        ]));
        if a < end {
            break;
        }
    }
    best.unwrap_or(Value::Null)
}

fn read_tick(v: &Value) -> u64 {
    v.as_str().and_then(|s| s.parse().ok()).unwrap_or(0)
}

// Work on the dump's time index. A display bucket may hide a short pulse.
fn seek(signal: &Signal, times: &[u64], request: &Value) -> Option<u64> {
    let changes = signal.time_indices();
    let pivot = read_tick(&request["at"]);
    let kind = request["kind"].as_str()?;
    let bit = request["bit"].as_u64().map(|n| n as usize);
    let sample = |i: usize| {
        let raw = value(signal, changes[i]);
        match bit {
            Some(b) => raw.get(b..=b).unwrap_or("?").to_owned(),
            None => raw,
        }
    };
    let time = |i: usize| times[changes[i] as usize];
    let matches = |i: usize| {
        let now = sample(i);
        if i == 0 {
            return (kind == "x" || kind == "z") && now.to_ascii_lowercase().contains(kind);
        }
        let old = sample(i - 1);
        match kind {
            "rise" => old == "0" && now == "1",
            "fall" => old == "1" && now == "0",
            "x" | "z" => now.to_ascii_lowercase().contains(kind)
                && !old.to_ascii_lowercase().contains(kind),
            _ => old != now,
        }
    };
    let before = changes.partition_point(|&k| times[k as usize] < pivot);
    let after = changes.partition_point(|&k| times[k as usize] <= pivot);
    if kind == "snap" {
        let tolerance = read_tick(&request["radius"]);
        let near = |i: &usize| time(*i).abs_diff(pivot) <= tolerance;
        let left = (0..after).rev().take_while(near).find(|&i| matches(i));
        let right = (before..changes.len()).take_while(near).find(|&i| matches(i));
        return left.into_iter().chain(right).map(time).min_by_key(|t| t.abs_diff(pivot));
    }
    if request["back"] == true {
        (0..before).rev().find(|&i| matches(i)).map(time)
    } else {
        (after..changes.len()).find(|&i| matches(i)).map(time)
    }
}

fn run() -> Result<(), Box<dyn std::error::Error>> {
    let path = std::env::args_os().nth(1).ok_or("missing waveform")?;
    if !std::fs::metadata(&path)?.is_file() {
        return Err("expected a regular file".into());
    }
    let mut wave = simple::read(path)?;
    let h = wave.hierarchy();
    let mut ids = Vec::new();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for id in h.all_vars() {
        let v = &h[id];
        let range = v
            .index()
            .map(|i| {
                if i.msb() == i.lsb() {
                    format!("[{}]", i.lsb())
                } else {
                    format!("[{}:{}]", i.msb(), i.lsb())
                }
            })
            .unwrap_or_default();
        ids.push(v.signal_ref());
        writeln!(out, "{}", json!([v.full_name(h), range, v.length(h)]))?;
    }
    let unit = h
        .timescale()
        .map(|t| {
            format!(
                "{} {}",
                t.factor,
                match t.unit.to_exponent() {
                    Some(-15) => "fs",
                    Some(-12) => "ps",
                    Some(-9) => "ns",
                    Some(-6) => "µs",
                    Some(-3) => "ms",
                    Some(0) => "s",
                    Some(-18) => "as",
                    Some(-21) => "zs",
                    _ => "tick",
                }
            )
        })
        .unwrap_or_else(|| "1 tick".into());
    let times = wave.time_table();
    writeln!(
        out,
        "{}",
        json!({"seek":true,"unit":unit,"end":times.last().unwrap_or(&1).to_string()})
    )?;
    out.flush()?;
    let mut loaded: Vec<SignalRef> = Vec::new();
    for line in io::stdin().lock().lines() {
        let req: Value = serde_json::from_str(&line?)?;
        if let Some(id) = req["seek"].as_u64().and_then(|id| ids.get(id as usize)) {
            if !loaded.contains(id) {
                wave.load_signals(&[*id]);
                loaded.push(*id);
            }
            let hit = wave.get_signal(*id)
                .and_then(|sig| seek(sig, wave.time_table(), &req))
                .map(|tick| tick.to_string());
            writeln!(out, "{}", json!({"seek":req["seq"], "hit":hit, "marker":req["marker"], "snap":req["kind"] == "snap"}))?;
            out.flush()?;
            continue;
        }
        let start = read_tick(&req["start"]);
        let end = read_tick(&req["end"]).max(start);
        let a = read_tick(&req["a"]);
        let pixels = req["pixels"].as_u64().unwrap_or(800).clamp(1, 4096);
        let rows: Vec<_> = req["ids"]
            .as_array()
            .ok_or("missing ids")?
            .iter()
            .filter_map(|v| ids.get(v.as_u64()? as usize).copied())
            .collect();
        let stale: Vec<_> = loaded
            .iter()
            .filter(|s| !rows.contains(s))
            .copied()
            .collect();
        wave.unload_signals(&stale);
        wave.load_signals(&rows);
        loaded = rows;
        let times = wave.time_table();
        let lookup = |tick| times.partition_point(|&t| t <= tick).checked_sub(1);
        let mut result = Vec::new();
        let cycle = req["clock"]
            .as_u64()
            .and_then(|id| ids.get(id as usize))
            .filter(|id| loaded.contains(id))
            .and_then(|id| wave.get_signal(*id))
            .map(|signal| local_cycle(signal, times, a));
        for &id in &loaded {
            let Some(sig) = wave.get_signal(id) else {
                result.push(json!([]));
                continue;
            };
            let at = |t| {
                lookup(t)
                    .map(|i| value(sig, i as u32))
                    .unwrap_or_else(|| "?".into())
            };
            let changes = sig.time_indices();
            let mut i = changes.partition_point(|&k| times[k as usize] <= start);
            let mut points = vec![json!([start.to_string(), at(start)])];
            // Preserve both the first and last transition in dense pixel bins.
            while i < changes.len() {
                let t = times[changes[i] as usize];
                if t > end {
                    break;
                }
                points.push(json!([t.to_string(), value(sig, changes[i])]));
                let step = (end - start) / pixels;
                let limit = t.saturating_add(step.saturating_sub(1)).min(end);
                let mut j = i + 1;
                if j < changes.len() && times[changes[j] as usize] <= limit {
                    j += changes[j..].partition_point(|&k| times[k as usize] <= limit);
                    let k = changes[j - 1];
                    points.push(json!([times[k as usize].to_string(), value(sig, k), true]));
                }
                i = j;
            }
            result.push(json!([at(a), points]));
        }
        writeln!(
            out,
            "{}",
            json!({"seq":req["seq"],"rows":result,"cycle":cycle})
        )?;
        out.flush()?;
    }
    Ok(())
}
fn main() {
    if let Err(e) = run() {
        eprintln!("{e}");
        std::process::exit(1);
    }
}
