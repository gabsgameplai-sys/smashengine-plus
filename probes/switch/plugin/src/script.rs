//! Run configuration, input script (probes/TRACE.md §1) and menu script (menu_ultimate.txt).
use std::collections::HashMap;

/// A pad state for one port: game-agnostic letters (TRACE.md) and sticks in -1..1.
#[derive(Copy, Clone, Default, Debug, PartialEq)]
pub struct Input {
    pub buttons: u32, // bit per letter, see BUTTONS
    pub stick: [f32; 2],
    pub cstick: [f32; 2],
    pub trig: [f32; 2],
    /// extra raw nn::hid button bits (menus only: e.g. L+R+A to quit a paused match)
    pub hid: u64,
}

/// Letters of the shared input-script format, in bit order.
pub const BUTTONS: &str = "ABXYZRLSudlr";

pub fn parse_buttons(s: &str) -> u32 {
    if s == "-" {
        return 0;
    }
    s.chars().filter_map(|c| BUTTONS.find(c)).fold(0, |a, i| a | 1 << i)
}

#[derive(Default, Clone)]
pub struct Script {
    pub fighters: Vec<String>,
    pub stage: Option<String>,
    pub items_off: bool,
    pub dummy: [bool; 8],
    /// (tick, port, percent)
    pub percent: Vec<(u32, usize, f32)>,
    /// per port: (tick, input), sorted by tick
    pub inputs: [Vec<(u32, Input)>; 8],
    /// match options (TRACE.md §1), play mode only: "time <minutes>"; "cpu <port> [<level>]" and
    /// "costume <port> <n>" are accepted and not applied (NOTES.md "Play mode")
    pub time_min: Option<u32>,
    /// "stocks <n>" (traces and play mode): the stock rule with n stocks, set in the rule set the in-game sequence
    /// applies (rules.rs rules_apply; NOTES.md "Stock matches")
    pub stocks: Option<u32>,
    /// play mode, "human <port>": the port's player entry stays a human (type 0) where the demo's setup makes it a
    /// CPU (NOTES.md "Human player 2")
    pub human: [bool; 8],
    /// "place <tick> <port> <x> <y> <facing>": the playtest's place of that fighter at that tick (place.rs; tests)
    pub place: Vec<(u32, usize, f32, f32, f32)>,
}

impl Script {
    pub fn parse(text: &str) -> Result<Script, String> {
        let mut s = Script { items_off: true, ..Default::default() };
        for (n, raw) in text.lines().enumerate() {
            let line = raw.split('#').next().unwrap().trim();
            if line.is_empty() {
                continue;
            }
            let f: Vec<&str> = line.split_whitespace().collect();
            let bad = || format!("script line {}: {}", n + 1, raw);
            match f[0] {
                "fighters" => s.fighters = f[1..].iter().map(|x| x.to_string()).collect(),
                "stage" => s.stage = Some(f.get(1).ok_or_else(bad)?.to_string()),
                "skip_entry" => {} // not supported: the entrance plays (NOTES.md)
                "items" => s.items_off = f.get(1) != Some(&"on"),
                "dummy" => s.dummy[f.get(1).and_then(|v| v.parse::<usize>().ok()).ok_or_else(bad)?] = true,
                "time" => s.time_min = Some(f.get(1).and_then(|v| v.parse().ok()).ok_or_else(bad)?),
                "human" => s.human[f.get(1).and_then(|v| v.parse::<usize>().ok()).filter(|p| *p < 8).ok_or_else(bad)?] = true,
                "stocks" => s.stocks = Some(f.get(1).and_then(|v| v.parse().ok()).filter(|n| (1..=99).contains(n)).ok_or_else(bad)?),
                "cpu" | "costume" => {}
                "place" => {
                    let num = |i: usize| f.get(i).and_then(|v| v.parse::<f32>().ok()).ok_or_else(bad);
                    let tick = f.get(1).and_then(|v| v.parse().ok()).ok_or_else(bad)?;
                    let port = f.get(2).and_then(|v| v.parse::<usize>().ok()).filter(|p| *p < 8).ok_or_else(bad)?;
                    s.place.push((tick, port, num(3)?, num(4)?, num(5)?));
                }
                "percent" => {
                    let port = f.get(1).and_then(|v| v.parse().ok()).ok_or_else(bad)?;
                    let val = f.get(2).and_then(|v| v.parse().ok()).ok_or_else(bad)?;
                    let tick = f.get(3).and_then(|v| v.parse().ok()).unwrap_or(0);
                    s.percent.push((tick, port, val));
                }
                t if t.chars().all(|c| c.is_ascii_digit()) => {
                    if f.len() < 5 {
                        return Err(bad());
                    }
                    let num = |i: usize| f.get(i).and_then(|v| v.parse::<f32>().ok());
                    let tick: u32 = t.parse().map_err(|_| bad())?;
                    let port: usize = f[1].parse().map_err(|_| bad())?;
                    let inp = Input {
                        buttons: parse_buttons(f[2]),
                        stick: [num(3).ok_or_else(bad)?, num(4).ok_or_else(bad)?],
                        cstick: [num(5).unwrap_or(0.0), num(6).unwrap_or(0.0)],
                        trig: [num(7).unwrap_or(0.0), num(8).unwrap_or(0.0)],
                        hid: 0,
                    };
                    if port >= 8 {
                        return Err(bad());
                    }
                    s.inputs[port].push((tick, inp));
                }
                _ => return Err(bad()),
            }
        }
        for v in s.inputs.iter_mut() {
            v.sort_by_key(|x| x.0);
        }
        for (p, d) in s.dummy.iter().enumerate() {
            if *d && !s.inputs[p].is_empty() {
                return Err(format!("script: port {} is a dummy but has input lines", p));
            }
        }
        Ok(s)
    }

    /// The input held by `port` on `tick` (inputs hold until the next line for that port).
    pub fn input_at(&self, port: usize, tick: u32) -> Input {
        let v = &self.inputs[port];
        match v.partition_point(|x| x.0 <= tick) {
            0 => Input::default(),
            i => v[i - 1].1,
        }
    }
}

/// One step of the menu script (menu_ultimate.txt).
#[derive(Clone, Debug)]
pub enum MenuStep {
    /// press <buttons> for 6 polls every <every> polls until a scene table containing <needle> is registered
    PressUntil { needle: String, buttons: u32, every: u32 },
    Wait(u32),
    Pad { polls: u32, input: Input },
    /// the match about to start has items off: the in-game sequence applies the rule set with its item
    /// frequency at "none" (rules.rs)
    ItemsOff,
    /// menus done: the match is loading
    Go,
}

pub fn parse_menu(text: &str) -> Result<Vec<MenuStep>, String> {
    let mut out = Vec::new();
    for (n, raw) in text.lines().enumerate() {
        let line = raw.split('#').next().unwrap().trim();
        if line.is_empty() {
            continue;
        }
        let f: Vec<&str> = line.split_whitespace().collect();
        let bad = || format!("menu line {}: {}", n + 1, raw);
        let int = |i: usize| f.get(i).and_then(|v| v.parse::<u32>().ok()).ok_or_else(bad);
        let flt = |i: usize| f.get(i).and_then(|v| v.parse::<f32>().ok()).unwrap_or(0.0);
        out.push(match f[0] {
            "press_until" => MenuStep::PressUntil {
                needle: f.get(1).ok_or_else(bad)?.to_string(),
                buttons: parse_buttons(f.get(2).ok_or_else(bad)?),
                every: int(3)?,
            },
            "wait" => MenuStep::Wait(int(1)?),
            "hid" => MenuStep::Pad {
                polls: int(1)?,
                input: Input { hid: u64::from_str_radix(f.get(2).ok_or_else(bad)?.trim_start_matches("0x"), 16).map_err(|_| bad())?, ..Default::default() },
            },
            "pad" => MenuStep::Pad {
                polls: int(1)?,
                input: Input { buttons: parse_buttons(f.get(2).ok_or_else(bad)?), stick: [flt(3), flt(4)], ..Default::default() },
            },
            "items_off" => MenuStep::ItemsOff,
            "go" => MenuStep::Go,
            _ => return Err(bad()),
        });
    }
    Ok(out)
}

pub fn parse_args(text: &str) -> HashMap<String, String> {
    text.lines()
        .filter_map(|l| l.split_once('='))
        .map(|(k, v)| (k.trim().to_string(), v.trim().to_string()))
        .collect()
}
