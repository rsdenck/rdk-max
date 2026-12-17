use serde::{Deserialize, Serialize};
use std::ffi::{CStr, CString};
use std::fs;
use std::io::Write;
use std::os::raw::c_char;
use std::path::PathBuf;
use std::process::Command;
use std::sync::Mutex;
use std::time::Instant;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Config {
    pub assistant_name: String,
    pub accent: String,
    pub theme_mode: String,
    pub tts_voice: String,
    pub tts_rate: i32,
    pub tts_pitch: i32,
    pub nvidia_api_key: String,
    pub nvidia_model: String,
    pub language: String,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            assistant_name: "Matrix".into(),
            accent: "#19E28C".into(),
            theme_mode: "dark".into(),
            tts_voice: "pt-br".into(),
            tts_rate: 175,
            tts_pitch: 50,
            nvidia_api_key: String::new(),
            nvidia_model: "qwen/qwen4-35b-a3b".into(),
            language: "pt-BR".into(),
        }
    }
}

fn config_dir() -> Option<PathBuf> {
    let home = std::env::var_os("HOME")?;
    Some(PathBuf::from(home).join(".config").join("matrix"))
}
fn config_path() -> Option<PathBuf> { Some(config_dir()?.join("config.toml")) }

pub fn load_config() -> Config {
    let mut cfg = Config::default();
    if let Some(p) = config_path() {
        if let Ok(s) = fs::read_to_string(&p) {
            if let Ok(file_cfg) = toml::from_str::<Config>(&s) {
                cfg = file_cfg;
            }
        }
    }
    if let Ok(k) = std::env::var("MATRIX_NVIDIA_API_KEY") {
        let k = k.trim().to_string();
        if !k.is_empty() { cfg.nvidia_api_key = k; }
    }
    if let Ok(m) = std::env::var("MATRIX_NVIDIA_MODEL") {
        let m = m.trim().to_string();
        if !m.is_empty() { cfg.nvidia_model = m; }
    }
    cfg
}

pub fn save_config(cfg: &Config) -> Result<(), String> {
    let dir = config_dir().ok_or("HOME not set")?;
    fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    let path = config_path().ok_or("no path")?;
    // persist as-is (key may be provided explicitly)
    let data = toml::to_string_pretty(cfg).map_err(|e| e.to_string())?;
    let tmp = dir.join(format!("config.{}.tmp", std::process::id()));
    let mut f = fs::OpenOptions::new().write(true).create_new(true).open(&tmp).map_err(|e| e.to_string())?;
    f.write_all(data.as_bytes()).map_err(|e| e.to_string())?;
    f.sync_all().map_err(|e| e.to_string())?;
    fs::rename(tmp, path).map_err(|e| e.to_string())?;
    Ok(())
}

static LAST_NET: Mutex<Option<(u64, u64, u64, Instant)>> = Mutex::new(None);

pub fn sysinfo() -> String {
    let stat = fs::read_to_string("/proc/stat").unwrap_or_default();
    let cpu_line = stat.lines().next().unwrap_or("");
    let cpu: Vec<u64> = cpu_line.split_whitespace().skip(1).take(8).filter_map(|x| x.parse().ok()).collect();
    let total: u64 = cpu.iter().sum();
    let idle: u64 = cpu.get(3).copied().unwrap_or(0) + cpu.get(4).copied().unwrap_or(0);
    let mem = fs::read_to_string("/proc/meminfo").unwrap_or_default();
    let val = |key: &str| -> f64 {
        mem.lines().find(|s| s.starts_with(key))
            .and_then(|s| s.split_whitespace().nth(1))
            .and_then(|v| v.parse::<f64>().ok()).unwrap_or(0.0)
    };
    let mem_total = val("MemTotal:");
    let mem_avail = val("MemAvailable:");
    let ram = if mem_total > 0.0 { 100.0 * (1.0 - mem_avail / mem_total) } else { 0.0 };
    let rx: u64 = fs::read_to_string("/proc/net/dev").unwrap_or_default().lines().filter_map(|s| {
        let (name, data) = s.split_once(':')?;
        if name.trim() == "lo" { return None; }
        data.split_whitespace().next()?.parse::<u64>().ok()
    }).sum();
    let now = Instant::now();
    let mut lock = LAST_NET.lock().ok();
    let (cpu_s, net_s) = if let Some(ref mut slot) = lock {
        let prev = slot.replace((total, idle, rx, now));
        match prev {
            Some((t, i, b, when)) if total > t => {
                let dt = (total - t) as f64;
                let usage = 100.0 * (1.0 - (idle.saturating_sub(i) as f64 / dt));
                let secs = now.duration_since(when).as_secs_f64().max(0.001);
                let rate = rx.saturating_sub(b) as f64 / 1024.0 / secs;
                (format!("{:.1}%", usage.clamp(0.0, 100.0)), format!("{:.1} KiB/s", rate))
            }
            _ => ("...".into(), "...".into())
        }
    } else { ("...".into(), "...".into()) };
    format!("{}|{:.1}%|{}", cpu_s, ram, net_s)
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ExecResult {
    pub ok: bool,
    pub code: i32,
    pub stdout: String,
    pub stderr: String,
}

pub fn run_exec(cmd: &str, as_root: bool) -> ExecResult {
    let cmd = cmd.trim();
    if cmd.is_empty() {
        return ExecResult { ok: false, code: 1, stdout: String::new(), stderr: "comando vazio".into() };
    }
    let (prog, args): (String, Vec<String>) = if as_root {
        // prefer pkexec for graphical auth; fallback to sudo -n
        if which("pkexec") {
            ("pkexec".into(), vec!["bash".into(), "-lc".into(), cmd.into()])
        } else {
            ("sudo".into(), vec!["-n".into(), "bash".into(), "-lc".into(), cmd.into()])
        }
    } else {
        ("bash".into(), vec!["-lc".into(), cmd.into()])
    };
    match Command::new(&prog).args(&args).output() {
        Ok(o) => {
            let code = o.status.code().unwrap_or(-1);
            let mut stdout = String::from_utf8_lossy(&o.stdout).to_string();
            let mut stderr = String::from_utf8_lossy(&o.stderr).to_string();
            let limit = 12000usize;
            if stdout.len() > limit { stdout.truncate(limit); stdout.push_str("\n...[truncado]"); }
            if stderr.len() > limit { stderr.truncate(limit); stderr.push_str("\n...[truncado]"); }
            ExecResult { ok: code == 0, code, stdout, stderr }
        }
        Err(e) => ExecResult { ok: false, code: 127, stdout: String::new(), stderr: format!("falha ao executar: {}", e) }
    }
}

fn which(bin: &str) -> bool {
    std::env::var_os("PATH").map(|p| std::env::split_paths(&p).any(|d| d.join(bin).is_file())).unwrap_or(false)
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct ActionSet {
    pub name: Option<String>,
    pub accent: Option<String>,
    pub tts_voice: Option<String>,
    pub tts_rate: Option<i32>,
    pub tts_pitch: Option<i32>,
    pub theme: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct Action {
    pub cmd: Option<String>,
    pub root: Option<bool>,
    pub set: Option<ActionSet>,
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct AiReply {
    pub say: String,
    pub actions: Vec<Action>,
}

#[derive(Serialize)]
struct ChatReq<'a> {
    model: &'a str,
    messages: Vec<Msg<'a>>,
    temperature: f32,
    max_tokens: u32,
}
#[derive(Serialize)]
struct Msg<'a> { role: &'a str, content: &'a str }
#[derive(Deserialize)]
struct ChatResp { choices: Option<Vec<Choice>> }
#[derive(Deserialize)]
struct Choice { message: Option<CMsg> }
#[derive(Deserialize)]
struct CMsg { content: Option<String> }

pub fn ask_nvidia(prompt: &str, context_json: &str) -> AiReply {
    let cfg = load_config();
    if cfg.nvidia_api_key.trim().is_empty() {
        return local_fallback(prompt, &cfg, "Chave NVIDIA não configurada. Defina MATRIX_NVIDIA_API_KEY ou salve em ~/.config/matrix/config.toml.");
    }
    let system = build_system_prompt(&cfg);
    let mut user = String::new();
    user.push_str("CONTEXTO:\n");
    user.push_str(context_json);
    user.push_str("\n\nPEDIDO DO USUARIO:\n");
    user.push_str(prompt);

    let body = ChatReq {
        model: &cfg.nvidia_model,
        messages: vec![Msg { role: "system", content: &system }, Msg { role: "user", content: &user }],
        temperature: 0.2,
        max_tokens: 700,
    };
    let client = match reqwest::blocking::Client::builder().timeout(std::time::Duration::from_secs(45)).build() {
        Ok(c) => c,
        Err(e) => return local_fallback(prompt, &cfg, &format!("erro cliente http: {}", e)),
    };
    let resp = client.post("https://integrate.api.nvidia.com/v1/chat/completions")
        .bearer_auth(cfg.nvidia_api_key.trim())
        .json(&body)
        .send();
    let resp = match resp {
        Ok(r) => r,
        Err(e) => return local_fallback(prompt, &cfg, &format!("falha de rede: {}", e)),
    };
    if !resp.status().is_success() {
        let status = resp.status();
        let t = resp.text().unwrap_or_default();
        return local_fallback(prompt, &cfg, &format!("erro NVIDIA {}: {}", status, truncate(&t, 200)));
    }
    let parsed: ChatResp = match resp.json() {
        Ok(p) => p,
        Err(e) => return local_fallback(prompt, &cfg, &format!("resposta inválida: {}", e)),
    };
    let content = parsed.choices.unwrap_or_default().into_iter().next()
        .and_then(|c| c.message).and_then(|m| m.content).unwrap_or_default();
    parse_ai_reply(&content, prompt, &cfg)
}

fn build_system_prompt(cfg: &Config) -> String {
    let mut s = String::new();
    s.push_str(&format!("Você é {}, um assistente de controle TOTAL do Linux. Você pode ver, diagnosticar e operar tudo no computador do usuário.\n", cfg.assistant_name));
    s.push_str("Responda SEMPRE e SOMENTE com JSON válido (sem markdown, sem texto fora do JSON) neste formato exato:\n");
    s.push_str("{\"say\":\"fala curta ao usuário\",\"actions\":[{\"cmd\":\"comando bash\",\"root\":false}]}\n");
    s.push_str("Para mudar config use set: {\"say\":\"ok\",\"actions\":[{\"set\":{\"name\":\"Jarvis\",\"accent\":\"#00D4FF\",\"tts_voice\":\"pt-br+f3\"}}]}\n");
    s.push_str("REGRAS IMPORTANTES:\n");
    s.push_str("- Você DEVE agir: transforme pedidos em comandos reais em actions[]. Prefira executar a apenas explicar.\n");
    s.push_str("- Você tem acesso completo: pode abrir apps, criar/editar arquivos, gerenciar rede, containers, serviços, processos, pacotes, tudo.\n");
    s.push_str("- CONTROLE DE DESKTOP/TELA: use xdotool (clicar, digitar, teclas, mover mouse), wmctrl (janelas), xrandr (listar/controlar monitores HDMI/VGA/eDP/DP), scrot/import para screenshot. Você pode navegar por TODA a tela e por todas as telas/monitores.\n");
    s.push_str("- AUDIO: use pactl/wpctl/amixer para controlar todas as entradas e saídas de som (volume, mute, trocar dispositivo, listar sinks/sources).\n");
    s.push_str("- Para ABRIR APP: retorne cmd como: nohup firefox >/dev/null 2>&1 & disown (substitua firefox pelo app). Use o nome do executável.\n");
    s.push_str("- Para PERGUNTAS/DIAGNÓSTICO: execute comandos e depois responda com o resultado em say.\n");
    s.push_str("- Use SEMPRE o formato actions com campo cmd. NUNCA use type/name/open_application.\n");
    s.push_str("- Exemplos: abrir app e operar -> 'nohup podman-desktop >/dev/null 2>&1 & disown' e depois xdotool para interagir; wifi lento -> nmcli dev wifi list; iw dev; ping -c 5 8.8.8.8; ip route; journalctl -u NetworkManager -n 80 --no-pager.\n");
    s.push_str("- Para múltiplas etapas, retorne vários actions na ordem correta (serão executados em sequência e a saída será mostrada ao usuário).\n");
    s.push_str("- Para abrir apps GUI use: nohup <app> >/dev/null 2>&1 & disown (ex: nohup podman-desktop >/dev/null 2>&1 & disown).\n");
    s.push_str("- Para diagnosticar (ex: wifi lento), execute comandos de investigação: nmcli dev wifi, iwconfig, ip a, ping -c 4, ss -tulpn, journalctl -u NetworkManager --no-pager -n 50, etc. Depois resuma o achado em \"say\".\n");
    s.push_str("- Para instalar apps: detecte gerenciador (apt-get/dnf/pacman/zypper/flatpak/snap) e use o correto; use root:true quando necessário.\n");
    s.push_str("- Para Podman/Docker: use podman/docker CLI (ex: podman run -d --name web -p 8080:80 nginx). Se faltar, instale.\n");
    s.push_str("- Use root:true para comandos que precisam de privilégio (instalação, systemctl, etc).\n");
    s.push_str("- Para mudar cor/voz/nome do assistente, use o campo \"set\". Ex: {\"say\":\"Agora sou Jarvis.\",\"actions\":[{\"set\":{\"name\":\"Jarvis\"}}]}\n");
    s.push_str("- \"say\" deve ser curto e natural (será falado por TTS). Coloque o resultado/diagnóstico principal em say.\n");
    s.push_str("- Se o pedido for só conversa, retorne actions:[].\n");
    s.push_str("- Nunca invente saída; proponha comandos para obter a saída real.\n");
    s.push_str(&format!("- Sistema: Linux. Assistente: {}. Idioma: {}.\n", cfg.assistant_name, cfg.language));
    s.push_str("- Seja proativo, completo e seguro com dados do usuário.");
    s
}

fn parse_ai_reply(content: &str, prompt: &str, cfg: &Config) -> AiReply {
    let trimmed = content.trim();
    if let Ok(r) = serde_json::from_str::<AiReply>(trimmed) {
        return normalize_reply(r);
    }
    if let Some(start) = trimmed.find('{') {
        if let Some(end) = trimmed.rfind('}') {
            if end > start {
                let slice = &trimmed[start..=end];
                if let Ok(r) = serde_json::from_str::<AiReply>(slice) {
                    return normalize_reply(r);
                }
                if let Ok(v) = serde_json::from_str::<serde_json::Value>(slice) {
                    let say = v.get("say").and_then(|x| x.as_str()).unwrap_or("Ok.").to_string();
                    let mut actions: Vec<Action> = vec![];
                    if let Some(arr) = v.get("actions").and_then(|x| x.as_array()) {
                        for a in arr {
                            let typ = a.get("type").and_then(|x| x.as_str()).unwrap_or("").to_lowercase();
                            let name = a.get("name").and_then(|x| x.as_str()).unwrap_or("");
                            let app = a.get("app").and_then(|x| x.as_str()).unwrap_or("");
                            let cmd = a.get("cmd").or_else(|| a.get("command")).and_then(|x| x.as_str()).unwrap_or("");
                            if !cmd.is_empty() {
                                actions.push(Action { cmd: Some(cmd.to_string()), root: a.get("root").and_then(|x| x.as_bool()), set: None });
                            } else if (typ.contains("open") || typ.contains("launch") || typ.contains("app")) && (!name.is_empty() || !app.is_empty()) {
                                let target = if !name.is_empty() { name } else { app };
                                let safe = target.replace('"', "").replace('\'', "").replace(';', " ").replace('|', " ");
                                actions.push(Action { cmd: Some(format!("nohup {} >/dev/null 2>&1 & disown", safe)), root: Some(false), set: None });
                            } else if (typ.contains("run") || typ.contains("shell") || typ.contains("exec")) && !name.is_empty() {
                                actions.push(Action { cmd: Some(name.to_string()), root: a.get("root").and_then(|x| x.as_bool()), set: None });
                            } else if a.get("set").is_some() {
                                let set: Option<ActionSet> = serde_json::from_value(a.get("set").cloned().unwrap_or_default()).ok();
                                actions.push(Action { cmd: None, root: None, set });
                            }
                        }
                    }
                    return normalize_reply(AiReply { say, actions });
                }
            }
        }
    }
    let say = trimmed.lines().next().unwrap_or("Entendido.").trim().to_string();
    let reply = AiReply { say: if say.is_empty() { "Entendido.".into() } else { truncate(&say, 500) }, actions: vec![] };
    let _ = (prompt, cfg);
    reply
}

fn normalize_reply(mut r: AiReply) -> AiReply {
    if r.say.trim().is_empty() { r.say = "Pronto.".into(); }
    r.say = truncate(r.say.trim(), 600);
    // keep only valid actions
    r.actions = r.actions.into_iter().filter(|a| {
        a.cmd.as_ref().map(|s| !s.trim().is_empty()).unwrap_or(false) || a.set.is_some()
    }).take(4).collect();
    r
}

fn local_fallback(prompt: &str, _cfg: &Config, reason: &str) -> AiReply {
    let lower = prompt.to_lowercase();
    // quick offline actions
    if lower.contains("abrir") || lower.contains("abre") || lower.contains("open") {
        let app = lower.split_whitespace().last().unwrap_or("").trim_matches(|c:char| !c.is_alphanumeric() && c!='-' && c!='_');
        let map = [("firefox","firefox"),("navegador","firefox"),("chrome","google-chrome"),("terminal","gnome-terminal"),("arquivos","nautilus"),("calculadora","gnome-calculator"),("podman","podman-desktop")];
        for (k,v) in map.iter() {
            if lower.contains(k) {
                return AiReply { say: format!("Abrindo {}.", k), actions: vec![Action{cmd:Some(format!("nohup {} >/dev/null 2>&1 & disown", v)), root:Some(false), set:None}] };
            }
        }
        if !app.is_empty() && app.len() > 2 {
            return AiReply { say: format!("Abrindo {}.", app), actions: vec![Action{cmd:Some(format!("nohup {} >/dev/null 2>&1 & disown", app)), root:Some(false), set:None}] };
        }
    }
    if lower.contains("hora") {
        let now = Command::new("date").arg("+%H:%M").output().ok().map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string()).unwrap_or_default();
        if !now.is_empty() { return AiReply { say: format!("Agora são {}.", now), actions: vec![] }; }
    }
    AiReply { say: format!("Sem conexão com a IA agora ({}). Tente de novo.", truncate(reason, 80)), actions: vec![] }
}

fn truncate(s: &str, n: usize) -> String {
    if s.chars().count() <= n { return s.to_string(); }
    s.chars().take(n).collect::<String>() + "..."
}

fn cstr_to_string(ptr: *const c_char) -> String {
    if ptr.is_null() { return String::new(); }
    unsafe { CStr::from_ptr(ptr).to_string_lossy().into_owned() }
}
fn to_cstring(s: String) -> *mut c_char {
    CString::new(s).unwrap_or_else(|_| CString::new("").unwrap()).into_raw()
}

#[no_mangle]
pub extern "C" fn matrix_version() -> *mut c_char { to_cstring("0.1.0".into()) }

#[no_mangle]
pub extern "C" fn matrix_config_get() -> *mut c_char {
    let cfg = load_config();
    let mut redacted = cfg.clone();
    if !redacted.nvidia_api_key.is_empty() {
        let k = &redacted.nvidia_api_key;
        let tail = if k.len() > 6 { &k[k.len()-6..] } else { "***" };
        redacted.nvidia_api_key = format!("***{}", tail);
    }
    to_cstring(serde_json::to_string(&redacted).unwrap_or_else(|_| "{}".into()))
}

#[no_mangle]
pub extern "C" fn matrix_config_get_full() -> *mut c_char {
    let cfg = load_config();
    to_cstring(serde_json::to_string(&cfg).unwrap_or_else(|_| "{}".into()))
}

#[no_mangle]
pub extern "C" fn matrix_config_set(json_ptr: *const c_char) -> *mut c_char {
    let s = cstr_to_string(json_ptr);
    let mut cfg = load_config();
    if let Ok(v) = serde_json::from_str::<serde_json::Value>(&s) {
        if let Some(x) = v.get("assistant_name").and_then(|x| x.as_str()) { let t=x.trim(); if !t.is_empty() { cfg.assistant_name = truncate(t, 40); } }
        if let Some(x) = v.get("accent").and_then(|x| x.as_str()) { let t=x.trim(); if !t.is_empty() { cfg.accent = truncate(t, 20); } }
        if let Some(x) = v.get("theme_mode").and_then(|x| x.as_str()) { cfg.theme_mode = x.trim().into(); }
        if let Some(x) = v.get("tts_voice").and_then(|x| x.as_str()) { let t=x.trim(); if !t.is_empty() { cfg.tts_voice = truncate(t, 60); } }
        if let Some(x) = v.get("tts_rate").and_then(|x| x.as_i64()) { cfg.tts_rate = (x as i32).clamp(80, 450); }
        if let Some(x) = v.get("tts_pitch").and_then(|x| x.as_i64()) { cfg.tts_pitch = (x as i32).clamp(0, 99); }
        if let Some(x) = v.get("nvidia_api_key").and_then(|x| x.as_str()) { cfg.nvidia_api_key = x.trim().into(); }
        if let Some(x) = v.get("nvidia_model").and_then(|x| x.as_str()) { let t=x.trim(); if !t.is_empty() { cfg.nvidia_model = truncate(t, 120); } }
        if let Some(x) = v.get("language").and_then(|x| x.as_str()) { let t=x.trim(); if !t.is_empty() { cfg.language = truncate(t, 20); } }
    } else {
        return to_cstring("err:invalid json".into());
    }
    match save_config(&cfg) {
        Ok(_) => to_cstring("ok".into()),
        Err(e) => to_cstring(format!("err:{}", e)),
    }
}

#[no_mangle]
pub extern "C" fn matrix_sysinfo() -> *mut c_char { to_cstring(sysinfo()) }

#[no_mangle]
pub extern "C" fn matrix_exec(cmd_ptr: *const c_char, as_root: i32) -> *mut c_char {
    let cmd = cstr_to_string(cmd_ptr);
    let r = run_exec(&cmd, as_root != 0);
    to_cstring(serde_json::to_string(&r).unwrap_or_else(|_| "{\"ok\":false,\"code\":1,\"stdout\":\"\",\"stderr\":\"serialize\"}".into()))
}

#[no_mangle]
pub extern "C" fn matrix_ask(prompt_ptr: *const c_char, context_ptr: *const c_char) -> *mut c_char {
    let prompt = cstr_to_string(prompt_ptr);
    let ctx = cstr_to_string(context_ptr);
    let r = ask_nvidia(&prompt, &ctx);
    to_cstring(serde_json::to_string(&r).unwrap_or_else(|_| "{\"say\":\"Erro interno.\",\"actions\":[]}".into()))
}

#[no_mangle]
pub extern "C" fn matrix_free(s: *mut c_char) {
    if s.is_null() { return; }
    unsafe { drop(CString::from_raw(s)); }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn parse_json_action() {
        let r = parse_ai_reply(r#"{"say":"ok","actions":[{"set":{"name":"Jarvis"}}]}"#, "oi", &Config::default());
        assert_eq!(r.say, "ok");
        assert_eq!(r.actions[0].set.as_ref().unwrap().name.as_deref(), Some("Jarvis"));
    }
    #[test]
    fn parse_embedded_json() {
        let r = parse_ai_reply("Aqui: {\"say\":\"Cor alterada\",\"actions\":[{\"set\":{\"accent\":\"#00FF00\"}}]} pronto", "muda cor", &Config::default());
        assert_eq!(r.actions[0].set.as_ref().unwrap().accent.as_deref(), Some("#00FF00"));
    }
    #[test]
    fn sysinfo_has_parts() {
        let s = sysinfo();
        assert_eq!(s.split('|').count(), 3);
    }
    #[test]
    fn exec_echo() {
        let r = run_exec("echo matrix-ok", false);
        assert!(r.ok);
        assert!(r.stdout.contains("matrix-ok"));
    }
}
