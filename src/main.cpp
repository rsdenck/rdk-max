#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>
#include <QDateTime>
#include <QStandardPaths>
#include <QDebug>
#include <unistd.h>

extern "C" {
  char* matrix_version();
  char* matrix_config_get();
  char* matrix_config_get_full();
  char* matrix_config_set(const char*);
  char* matrix_sysinfo();
  char* matrix_exec(const char*, int);
  char* matrix_ask(const char*, const char*);
  void  matrix_free(char*);
}

static QString coreString(char* p) {
  if (!p) return QString();
  QString s = QString::fromUtf8(p);
  matrix_free(p);
  return s;
}

class MatrixBridge : public QObject {
  Q_OBJECT
  Q_PROPERTY(double micLevel READ micLevel NOTIFY micLevelChanged)
  Q_PROPERTY(QString partial READ partial NOTIFY partialChanged)
  Q_PROPERTY(QString voiceState READ voiceState NOTIFY voiceStateChanged)
  Q_PROPERTY(bool voiceReady READ voiceReady NOTIFY voiceReadyChanged)
  Q_PROPERTY(QString assistantName READ assistantName NOTIFY assistantNameChanged)
  Q_PROPERTY(QString accent READ accent NOTIFY accentChanged)
  Q_PROPERTY(QString ttsVoice READ ttsVoice NOTIFY ttsVoiceChanged)
  Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
  Q_PROPERTY(QString lastReply READ lastReply NOTIFY lastReplyChanged)
  Q_PROPERTY(QString metrics READ metrics NOTIFY metricsChanged)
  Q_PROPERTY(QString themeMode READ themeMode NOTIFY themeModeChanged)

  void logLine(const QString &msg) {
    const QString dir = QStringLiteral("/var/log/matrix");
    QDir().mkpath(dir);
    const QString path = dir + "/max.log";
    QFile f(path);
    if (f.open(QIODevice::Append | QIODevice::Text)) {
      f.write(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss ").toUtf8());
      f.write(msg.toUtf8());
      f.write("\n");
      f.close();
    } else {
      const QString home = QDir::homePath() + "/.local/share/matrix";
      QDir().mkpath(home);
      QFile f2(home + "/matrix.log");
      if (f2.open(QIODevice::Append | QIODevice::Text)) {
        f2.write(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss ").toUtf8());
        f2.write(msg.toUtf8());
        f2.write("\n");
      }
    }
  }

  QProcess speech;
  QProcess voice;
  QProcess shell;
  QByteArray vbuf;
  double m_level = 0;
  QString m_partial;
  QString m_state = "repouso";
  bool m_ready = false;
  bool m_started = false;
  bool m_busy = false;
  QString m_name = "Matrix";
  QString m_accent = "#19E28C";
  QString m_ttsVoice = "pt-br";
  int m_ttsRate = 175;
  int m_ttsPitch = 50;
  QString m_theme = "dark";
  QString m_lastReply;
  QString m_metrics = "...|...|...";
  int m_agentRounds = 0;
  QString m_lastUserPrompt;

  QFutureWatcher<QString> askWatcher;

  QString callAsk(const QString &prompt, const QString &ctx) {
    QByteArray p = prompt.toUtf8();
    QByteArray c = ctx.toUtf8();
    return coreString(matrix_ask(p.constData(), c.constData()));
  }

  void loadConfig() {
    QString j = coreString(matrix_config_get_full());
    QJsonDocument d = QJsonDocument::fromJson(j.toUtf8());
    if (!d.isObject()) return;
    QJsonObject o = d.object();
    auto getS = [&](const char* k, const QString& def){ return o.value(k).toString(def); };
    m_name = getS("assistant_name", m_name).trimmed();
    if (m_name.isEmpty()) m_name = "Matrix";
    m_accent = getS("accent", m_accent).trimmed();
    m_ttsVoice = getS("tts_voice", m_ttsVoice).trimmed();
    m_theme = getS("theme_mode", m_theme).trimmed();
    m_ttsRate = o.value("tts_rate").toInt(m_ttsRate);
    m_ttsPitch = o.value("tts_pitch").toInt(m_ttsPitch);
  }

  bool saveConfigPatch(const QJsonObject &patch) {
    QJsonDocument d(patch);
    QByteArray b = d.toJson(QJsonDocument::Compact);
    QString r = coreString(matrix_config_set(b.constData()));
    return r == "ok";
  }

  QString normalize(QString s) const {
    s = s.toLower().trimmed();
    const QString from = QString::fromUtf8("áàãâäéèêëíìîïóòõôöúùûüç");
    const QString to   = QString::fromUtf8("aaaaaeeeeiiiiooooouuuuc");
    for (int i = 0; i < from.size() && i < to.size(); ++i) s.replace(from.at(i), to.at(i));
    s.replace(QRegularExpression("\\s+"), " ");
    return s;
  }

  QString colorFromName(const QString &n) const {
    QMap<QString, QString> m;
    m["verde"] = "#19E28C"; m["green"] = "#19E28C"; m["matrix"] = "#19E28C";
    m["laranja"] = "#FF7A18"; m["orange"] = "#FF7A18";
    m["azul"] = "#3DA9FC"; m["blue"] = "#3DA9FC";
    m["ciano"] = "#00D4FF"; m["cyan"] = "#00D4FF";
    m["roxo"] = "#A78BFA"; m["violeta"] = "#A78BFA"; m["purple"] = "#A78BFA";
    m["rosa"] = "#F472B6"; m["pink"] = "#F472B6";
    m["vermelho"] = "#EF4444"; m["red"] = "#EF4444";
    m["amarelo"] = "#FACC15"; m["yellow"] = "#FACC15";
    m["ambar"] = "#FFB25E"; m["amber"] = "#FFB25E";
    m["branco"] = "#E5E7EB"; m["white"] = "#E5E7EB";
    m["magma"] = "#FF4D2E";
    if (m.contains(n)) return m.value(n);
    QRegularExpression hex("^#?[0-9a-f]{6}$");
    if (hex.match(n).hasMatch()) {
      QString h = n; if (!h.startsWith('#')) h = "#" + h; return h.toUpper();
    }
    return QString();
  }

  bool tryLocalIntent(const QString &raw) {
    const QString s = normalize(raw);
    // name
    QRegularExpression nameRe("(?:mudar nome do assistente para|mude o nome do assistente para|mudar seu nome para|mude seu nome para|seu nome e|seu nome é|te chamar de|chamar voce de|chamar você de|me chame de|your name is|call you)\\s+(.+)$");
    auto nm = nameRe.match(s);
    if (nm.hasMatch()) {
      QString name = raw.trimmed();
      // extract from original to preserve case
      QRegularExpression nameReOrig("(?:mudar nome do assistente para|mude o nome do assistente para|mudar seu nome para|mude seu nome para|seu nome e|seu nome é|te chamar de|chamar voce de|chamar você de|me chame de|your name is|call you)\\s+(.+)$", QRegularExpression::CaseInsensitiveOption);
      auto nm2 = nameReOrig.match(raw.trimmed());
      if (nm2.hasMatch()) name = nm2.captured(1).trimmed();
      name.remove(QRegularExpression("[\"'\\.!]+$"));
      if (name.size() > 40) name = name.left(40);
      if (!name.isEmpty()) { applyName(name); say(QString("Pronto. Agora meu nome é %1.").arg(m_name)); return true; }
    }

    // color
    QRegularExpression colorRe("(?:mudar|mude|trocar|troque|alterar|altere|colocar|coloque|pôr|por|fica|ficar|deixa|deixe)?\\s*(?:a )?(?:cor|tema cor|accent|acento)\\s*(?:do sistema|da interface|do app)?\\s*(?:para|pra|em|=)?\\s*([#a-z0-9]+)");
    auto cm = colorRe.match(s);
    if (cm.hasMatch() && (s.contains("cor") || s.contains("acento") || s.contains("accent") || s.contains("color"))) {
      QString c = colorFromName(cm.captured(1).trimmed());
      if (!c.isEmpty()) { applyAccent(c); say("Cor alterada."); return true; }
    }
    // direct "ficar verde", "fica azul"
    QRegularExpression directColor("(?:fica|ficar|deixa|deixe)\\s+(verde|azul|ciano|roxo|violeta|rosa|vermelho|amarelo|laranja|ambar|branco|magma|green|blue|cyan|purple|pink|red|yellow|orange|white)");
    auto dm = directColor.match(s);
    if (dm.hasMatch()) {
      QString c = colorFromName(dm.captured(1));
      if (!c.isEmpty()) { applyAccent(c); say("Cor alterada."); return true; }
    }

    // voice
    if (s.contains("voz")) {
      if (s.contains("femin") || s.contains("mulher") || s.contains("female")) { applyVoice("pt-br+f3", m_ttsRate, 60); say("Voz feminina ativada."); return true; }
      if (s.contains("mascul") || s.contains("homem") || s.contains("male")) { applyVoice("pt-br+m3", m_ttsRate, 35); say("Voz masculina ativada."); return true; }
      if (s.contains("rapida") || s.contains("rápida") || s.contains("fast")) { applyVoice(m_ttsVoice, qMin(450,m_ttsRate+35), m_ttsPitch); say("Vou falar mais rápido."); return true; }
      if (s.contains("lenta") || s.contains("devagar") || s.contains("slow")) { applyVoice(m_ttsVoice, qMax(80,m_ttsRate-35), m_ttsPitch); say("Vou falar mais devagar."); return true; }
      if (s.contains("normal") || s.contains("padrao") || s.contains("padrão") || s.contains("default")) { applyVoice("pt-br", 175, 50); say("Voz padrão restaurada."); return true; }
      QRegularExpression voiceRe("(?:voz)\\s*(?:para|pra|=)?\\s*([a-z0-9+\\-]+)");
      auto vm = voiceRe.match(s);
      if (vm.hasMatch()) {
        QString v = vm.captured(1).trimmed();
        if (v.size() >= 2 && v != "do" && v != "da") { applyVoice(v, m_ttsRate, m_ttsPitch); say(QString("Voz alterada para %1.").arg(v)); return true; }
      }
    }

    // theme
    if (s.contains("tema claro") || s.contains("modo claro") || s.contains("light mode")) { applyTheme("light"); say("Tema claro ativado."); return true; }
    if (s.contains("tema escuro") || s.contains("modo escuro") || s.contains("dark mode")) { applyTheme("dark"); say("Tema escuro ativado."); return true; }

    return false;
  }

  void syncWakeName() {
    if (voice.state() == QProcess::Running) {
      QByteArray cmd = "SETWAKE " + m_name.toUtf8() + "\n";
      voice.write(cmd);
    }
  }
  void applyName(const QString &name) {
    m_name = name;
    saveConfigPatch(QJsonObject{{"assistant_name", m_name}});
    emit assistantNameChanged();
    syncWakeName();
  }
  void applyAccent(const QString &color) {
    m_accent = color;
    saveConfigPatch(QJsonObject{{"accent", m_accent}});
    emit accentChanged();
  }
  void applyVoice(const QString &voice, int rate, int pitch) {
    m_ttsVoice = voice; m_ttsRate = rate; m_ttsPitch = pitch;
    saveConfigPatch(QJsonObject{{"tts_voice", m_ttsVoice}, {"tts_rate", m_ttsRate}, {"tts_pitch", m_ttsPitch}});
    emit ttsVoiceChanged();
  }
  void applyTheme(const QString &mode) {
    m_theme = mode;
    saveConfigPatch(QJsonObject{{"theme_mode", m_theme}});
    emit themeModeChanged();
  }

  struct PendingAction { QString cmd; bool root=false; };

  void handleAiReply(const QString &json) {
    QJsonDocument d = QJsonDocument::fromJson(json.toUtf8());
    QJsonObject o = d.isObject() ? d.object() : QJsonObject();
    QString sayText = o.value("say").toString().trimmed();
    QJsonArray actions = o.value("actions").toArray();

    bool didConfig = false;
    QVector<PendingAction> cmds;
    for (const QJsonValue &v : actions) {
      QJsonObject a = v.toObject();
      if (a.contains("set") && a.value("set").isObject()) {
        QJsonObject set = a.value("set").toObject();
        if (set.contains("name")) { QString n = set.value("name").toString().trimmed(); if(!n.isEmpty()){ applyName(n); didConfig = true; } }
        if (set.contains("accent")) { QString c = set.value("accent").toString().trimmed(); if(!c.isEmpty()){ applyAccent(c); didConfig = true; } }
        if (set.contains("tts_voice")) {
          QString tv = set.value("tts_voice").toString().trimmed();
          int tr = set.value("tts_rate").toInt(m_ttsRate);
          int tp = set.value("tts_pitch").toInt(m_ttsPitch);
          if(!tv.isEmpty()){ applyVoice(tv,tr,tp); didConfig = true; }
        }
        if (set.contains("theme")) { QString t = set.value("theme").toString().trimmed(); if(!t.isEmpty()){ applyTheme(t); didConfig = true; } }
      }
      QString cmd = a.value("cmd").toString().trimmed();
      if (!cmd.isEmpty()) { PendingAction pa; pa.cmd = cmd; pa.root = a.value("root").toBool(false); cmds.append(pa); }
    }

    if (!sayText.isEmpty()) {
      m_lastReply = sayText;
      emit lastReplyChanged();
      emit replyReady(sayText);
      // don't speak yet if we have diagnostic commands to run? speak now for responsiveness
      say(sayText);
    } else if (didConfig) {
      m_lastReply = "Configuração atualizada.";
      emit lastReplyChanged();
      emit replyReady(m_lastReply);
      say(m_lastReply);
    }

    if (!cmds.isEmpty()) {
      runActionsAsync(cmds, m_agentRounds);
    } else {
      m_busy = false; emit busyChanged();
      m_agentRounds = 0;
    }
  }

  void runActionsAsync(const QVector<PendingAction> &cmds, int round) {
    m_busy = true; emit busyChanged();
    auto future = QtConcurrent::run([this, cmds, round]() -> QString {
      QJsonArray results;
      for (const auto &pa : cmds) {
        QByteArray b = pa.cmd.toUtf8();
        QString r = coreString(matrix_exec(b.constData(), pa.root ? 1 : 0));
        QJsonObject item;
        item["cmd"] = pa.cmd;
        item["root"] = pa.root;
        QJsonDocument dr = QJsonDocument::fromJson(r.toUtf8());
        if (dr.isObject()) {
          QJsonObject ro = dr.object();
          item["ok"] = ro.value("ok").toBool();
          item["code"] = ro.value("code").toInt();
          item["stdout"] = ro.value("stdout").toString();
          item["stderr"] = ro.value("stderr").toString();
        } else {
          item["raw"] = r;
        }
        results.append(item);
      }
      QJsonObject out;
      out["round"] = round;
      out["results"] = results;
      return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
    });
    // use a separate watcher for actions
    auto *w = new QFutureWatcher<QString>(this);
    connect(w, &QFutureWatcher<QString>::finished, this, [this, w, round]() {
      QString payload = w->result();
      w->deleteLater();
      QJsonDocument d = QJsonDocument::fromJson(payload.toUtf8());
      QJsonArray results = d.object().value("results").toArray();
      QString summary;
      bool hasDiagnostic = false;
      for (const QJsonValue &v : results) {
        QJsonObject r = v.toObject();
        QString cmd = r.value("cmd").toString();
        bool ok = r.value("ok").toBool();
        QString out = r.value("stdout").toString();
        QString err = r.value("stderr").toString();
        int code = r.value("code").toInt();
        emit actionLog(QString("[ação] %1").arg(cmd));
        emit runOutput(QString("$ %1\n").arg(cmd));
        if (!out.isEmpty()) emit runOutput(out + (out.endsWith('\n')?"":"\n"));
        if (!err.isEmpty()) emit runOutput(err + (err.endsWith('\n')?"":"\n"));
        if (!ok) emit runOutput(QString("[exit %1]\n").arg(code));
        summary += QString("CMD: %1\nCODE: %2\nOUT:\n%3\nERR:\n%4\n---\n").arg(cmd).arg(code).arg(out.left(2000), err.left(800));
        // heuristic: if command produced output and wasn't a background launcher, consider diagnostic
        if (!out.trimmed().isEmpty() && !cmd.contains("& disown") && !cmd.startsWith("nohup")) hasDiagnostic = true;
      }

      // If diagnostic output and we haven't looped too much, ask AI to summarize/decide next step
      if (hasDiagnostic && round < 1 && !m_lastUserPrompt.isEmpty()) {
        m_agentRounds = round + 1;
        QString followup = QString("RESULTADOS DOS COMANDOS EXECUTADOS (resuma para o usuário e, se precisar, proponha mais ações):\n%1\n\nPEDIDO ORIGINAL:\n%2")
          .arg(summary.left(6000), m_lastUserPrompt);
        // ask AI again for summary/follow-up
        QJsonObject ctx;
        ctx["assistant_name"] = m_name;
        ctx["accent"] = m_accent;
        ctx["tts_voice"] = m_ttsVoice;
        ctx["theme"] = m_theme;
        ctx["metrics"] = m_metrics;
        ctx["followup"] = true;
        QString ctxStr = QString::fromUtf8(QJsonDocument(ctx).toJson(QJsonDocument::Compact));
        auto future2 = QtConcurrent::run([this, followup, ctxStr]() { return callAsk(followup, ctxStr); });
        // connect to a one-shot watcher
        auto *w2 = new QFutureWatcher<QString>(this);
        connect(w2, &QFutureWatcher<QString>::finished, this, [this, w2]() {
          m_busy = false; emit busyChanged();
          QString json = w2->result();
          w2->deleteLater();
          // only take say + non-dangerous followups? just handle normally but prevent infinite loop
          QJsonDocument d2 = QJsonDocument::fromJson(json.toUtf8());
          QJsonObject o2 = d2.object();
          QString sayText = o2.value("say").toString().trimmed();
          if (!sayText.isEmpty()) {
            m_lastReply = sayText; emit lastReplyChanged(); emit replyReady(sayText); say(sayText);
          }
          // execute follow-up actions (one more round max via m_agentRounds guard)
          QJsonArray actions = o2.value("actions").toArray();
          QVector<PendingAction> more;
          for (const QJsonValue &v : actions) {
            QJsonObject a = v.toObject();
            QString cmd = a.value("cmd").toString().trimmed();
            if (!cmd.isEmpty()) { PendingAction pa; pa.cmd=cmd; pa.root=a.value("root").toBool(false); more.append(pa); }
          }
          if (!more.isEmpty() && m_agentRounds < 2) {
            m_agentRounds = 2; // prevent further loops
            runActionsAsync(more, 2);
          }
        });
        w2->setFuture(future2);
        return;
      }

      m_busy = false; emit busyChanged();
      m_agentRounds = 0;
    });
    w->setFuture(future);
  }

  void startVoice() {
    if (m_started) return;
    QString home = QDir::homePath();
    QStringList candidates;
    candidates << QCoreApplication::applicationDirPath() + "/voice/matrix_listen.py";
    candidates << QCoreApplication::applicationDirPath() + "/../voice/matrix_listen.py";
    candidates << QCoreApplication::applicationDirPath() + "/../../voice/matrix_listen.py";
    candidates << QCoreApplication::applicationDirPath() + "/../share/matrix/voice/matrix_listen.py";
    candidates << QDir(home).filePath(".local/share/matrix/voice/matrix_listen.py");
    candidates << "/usr/local/share/matrix/voice/matrix_listen.py";
    candidates << "/usr/share/matrix/voice/matrix_listen.py";
    candidates << "/opt/app/voice/matrix_listen.py";
    QString script;
    for (const QString &c : candidates) { if (QFile::exists(c)) { script = c; break; } }
    if (script.isEmpty()) return;

    QString py = "python3";
    QString venvPy = QDir(home).filePath(".local/share/matrix/venv/bin/python");
    if (QFile::exists(venvPy)) py = venvPy;

    m_started = true;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString model = QDir(home).filePath(".local/share/matrix/model");
    env.insert("RDK_AURORA_MODEL", model);
    env.insert("MATRIX_MODEL", model);
    env.insert("MATRIX_WAKE_NAME", m_name);
    env.insert("PYTHONUNBUFFERED", "1");
    const QString uid = QString::number(getuid());
    if (!env.contains("XDG_RUNTIME_DIR")) env.insert("XDG_RUNTIME_DIR", QString("/run/user/%1").arg(uid));
    if (!env.contains("PULSE_SERVER")) env.insert("PULSE_SERVER", QString("unix:/run/user/%1/pulse/native").arg(uid));
    if (!env.contains("DBUS_SESSION_BUS_ADDRESS")) env.insert("DBUS_SESSION_BUS_ADDRESS", QString("unix:path=/run/user/%1/bus").arg(uid));
    voice.setProcessEnvironment(env);
    voice.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&voice, &QProcess::readyReadStandardOutput, this, &MatrixBridge::readVoice);
    connect(&voice, &QProcess::readyReadStandardError, this, [this]{
      const QString err = QString::fromUtf8(voice.readAllStandardError()).trimmed();
      if (!err.isEmpty()) { logLine("voice_err: " + err); }
    });
    connect(&voice, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int code, QProcess::ExitStatus){
      logLine(QString("voice_exit:%1").arg(code));
      m_ready = false; m_started = false; emit voiceReadyChanged(); m_state = "repouso"; emit voiceStateChanged();
      QTimer::singleShot(1500, this, [this]{ startVoice(); });
    });
    logLine("voice_start: " + py + " " + script);
    voice.start(py, QStringList{"-u", script});
  }

  void readVoice() {
    vbuf += voice.readAllStandardOutput();
    int nl;
    while ((nl = vbuf.indexOf('\n')) >= 0) {
      QString line = QString::fromUtf8(vbuf.left(nl)).trimmed();
      vbuf.remove(0, nl + 1);
      if (line.isEmpty()) continue;
      if (line == "READY") { m_ready = true; emit voiceReadyChanged(); logLine("voice_ready"); }
      else if (line.startsWith("LEVEL ")) { bool ok=false; double v=line.mid(6).toDouble(&ok); if(ok && qAbs(v-m_level)>0.005){ m_level=v; emit micLevelChanged(); } }
      else if (line.startsWith("PART ")) { m_partial = line.mid(5); emit partialChanged(); }
      else if (line.startsWith("FINAL ")) { logLine("final: " + line.mid(6)); }
      else if (line.startsWith("WAKE")) {
        m_partial.clear(); emit partialChanged();
        m_state = "ouvindo"; emit voiceStateChanged();
        emit wakeDetected();
        say("Sim?");
        logLine("wake");
      }
      else if (line.startsWith("TEXT ")) {
        QString t = line.mid(5).trimmed();
        m_partial.clear(); emit partialChanged();
        if (!t.isEmpty()) {
          m_state = "pensando"; emit voiceStateChanged();
          emit heard(t);
          logLine("cmd_voice: " + t);
          processInput(t, true);
        }
      }
      else if (line.startsWith("STATE ")) {
        QString st = line.mid(6).trimmed();
        if (st.startsWith("wake:")) { logLine("wake_set:" + st.mid(5)); }
        else if (st.startsWith("source:")) { logLine("source:" + st.mid(7)); }
        else if (st.startsWith("source_try:")) { logLine("source_try:" + st.mid(11)); }
        else if (st == "ouvindo" || st == "repouso") { m_state = st; emit voiceStateChanged(); }
      }
      else if (line.startsWith("ERROR ")) { emit actionLog(QString("[voz] %1").arg(line)); logLine(line); }
    }
  }

public:
  explicit MatrixBridge(QObject *parent=nullptr): QObject(parent) {
    loadConfig();
    connect(&shell, &QProcess::readyReadStandardOutput, this, [this]{ emit runOutput(QString::fromUtf8(shell.readAllStandardOutput())); });
    connect(&shell, &QProcess::readyReadStandardError, this, [this]{ emit runOutput(QString::fromUtf8(shell.readAllStandardError())); });
    connect(&shell, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int code, QProcess::ExitStatus){ emit runFinished(code); });
    connect(&speech, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int, QProcess::ExitStatus){
      if (m_state == "falando") { m_state = "repouso"; emit voiceStateChanged(); }
    });
    connect(&askWatcher, &QFutureWatcher<QString>::finished, this, [this]{
      QString res = askWatcher.result();
      handleAiReply(res);
    });
    startVoice();
  }
  ~MatrixBridge() override {
    if (voice.state() != QProcess::NotRunning) { voice.write("QUIT\n"); voice.waitForFinished(400); voice.kill(); }
    if (speech.state() != QProcess::NotRunning) { speech.kill(); speech.waitForFinished(200); }
  }

  double micLevel() const { return m_level; }
  QString partial() const { return m_partial; }
  QString voiceState() const { return m_state; }
  bool voiceReady() const { return m_ready; }
  QString assistantName() const { return m_name; }
  QString accent() const { return m_accent; }
  QString ttsVoice() const { return m_ttsVoice; }
  bool busy() const { return m_busy; }
  QString lastReply() const { return m_lastReply; }
  QString metrics() const { return m_metrics; }
  QString themeMode() const { return m_theme; }

  Q_INVOKABLE void listen() {
    startVoice();
    if (voice.state() == QProcess::Running && m_ready) {
      voice.write("ARM\n");
      m_state = "ouvindo"; emit voiceStateChanged();
      logLine("manual_listen");
    } else {
      m_state = m_started ? "carregando" : "falha"; emit voiceStateChanged();
      logLine("listen_unavailable");
      emit actionLog("[voz] microfone indisponível. Verifique modelo em ~/.local/share/matrix/model.");
    }
  }
  Q_INVOKABLE void disarm() {
    if (voice.state() == QProcess::Running) voice.write("DISARM\n");
    m_state = "repouso"; emit voiceStateChanged();
  }
  Q_INVOKABLE bool voiceAvailable() const { return m_ready; }

  Q_INVOKABLE void say(QString s) {
    s = s.trimmed();
    if (s.isEmpty()) return;
    m_state = "falando"; emit voiceStateChanged();
    if (speech.state() != QProcess::NotRunning) { speech.kill(); speech.waitForFinished(100); }
    QStringList args;
    args << "-v" << m_ttsVoice << "-s" << QString::number(m_ttsRate) << "-p" << QString::number(m_ttsPitch) << s;
    speech.start("espeak-ng", args);
  }

  Q_INVOKABLE void tick() {
    m_metrics = coreString(matrix_sysinfo());
    emit metricsChanged();
  }
  Q_INVOKABLE QString sysSample() { tick(); return m_metrics; }

  Q_INVOKABLE void submit(QString text) { processInput(text, false); }

  void processInput(const QString &text, bool fromVoice) {
    const QString t = text.trimmed();
    if (t.isEmpty()) return;
    emit userText(t, fromVoice);
    logLine(QString("input(%1): %2").arg(fromVoice ? "voice" : "text", t));
    if (tryLocalIntent(t)) { logLine("local_intent"); return; }
    const QString n = normalize(t);
    if (n == "parar" || n == "pare" || n == "silencio" || n == "silêncio") {
      if (speech.state()!=QProcess::NotRunning) speech.kill();
      m_state = "repouso"; emit voiceStateChanged();
      m_lastReply = "Silêncio."; emit lastReplyChanged(); emit replyReady(m_lastReply);
      logLine("silence");
      return;
    }
    if (n == "status" || n == "status do sistema") {
      tick();
      const QStringList parts = m_metrics.split('|');
      QString msg = QString("CPU %1, RAM %2, rede %3.").arg(parts.value(0), parts.value(1), parts.value(2));
      m_lastReply = msg; emit lastReplyChanged(); emit replyReady(msg); say(msg); logLine("status_local"); return;
    }
    askAI(t);
  }

  Q_INVOKABLE void askAI(QString prompt) {
    prompt = prompt.trimmed();
    if (prompt.isEmpty() || m_busy) return;
    m_lastUserPrompt = prompt;
    m_agentRounds = 0;
    m_state = "pensando"; emit voiceStateChanged();
    m_busy = true; emit busyChanged();
    QJsonObject ctx;
    ctx["assistant_name"] = m_name;
    ctx["accent"] = m_accent;
    ctx["tts_voice"] = m_ttsVoice;
    ctx["theme"] = m_theme;
    ctx["cwd"] = QDir::currentPath();
    ctx["home"] = QDir::homePath();
    ctx["metrics"] = m_metrics;
    QString ctxStr = QString::fromUtf8(QJsonDocument(ctx).toJson(QJsonDocument::Compact));
    auto future = QtConcurrent::run([this, prompt, ctxStr]() { return callAsk(prompt, ctxStr); });
    askWatcher.setFuture(future);
  }

  Q_INVOKABLE bool run(QString cmd, bool asRoot=false) {
    cmd = cmd.trimmed();
    if (cmd.isEmpty()) return false;
    emit runOutput(QString("$ %1%2\n").arg(asRoot?"sudo ":"", cmd));
    QByteArray b = cmd.toUtf8();
    QString r = coreString(matrix_exec(b.constData(), asRoot ? 1 : 0));
    QJsonDocument d = QJsonDocument::fromJson(r.toUtf8());
    QJsonObject o = d.object();
    QString out = o.value("stdout").toString();
    QString err = o.value("stderr").toString();
    int code = o.value("code").toInt(-1);
    if (!out.isEmpty()) emit runOutput(out + (out.endsWith('\n')?"":"\n"));
    if (!err.isEmpty()) emit runOutput(err + (err.endsWith('\n')?"":"\n"));
    emit runFinished(code);
    return o.value("ok").toBool(false);
  }

  Q_INVOKABLE void runAsync(QString cmd, bool asRoot=false) {
    // fire and forget via QProcess for long running
    cmd = cmd.trimmed();
    if (cmd.isEmpty()) return;
    if (shell.state() != QProcess::NotRunning) {
      emit runOutput("[ocupado] já existe um processo em execução\n");
      return;
    }
    emit runOutput(QString("$ %1%2\n").arg(asRoot?"sudo ":"", cmd));
    QString prog; QStringList args;
    if (asRoot) { prog = "pkexec"; args << "bash" << "-lc" << cmd; }
    else { prog = "bash"; args << "-lc" << cmd; }
    shell.start(prog, args);
  }

  Q_INVOKABLE void setAssistantName(QString name) {
    name = name.trimmed(); if (name.isEmpty()) return;
    applyName(name); say(QString("Agora meu nome é %1.").arg(m_name));
  }
  Q_INVOKABLE void setAccent(QString color) {
    color = color.trimmed(); if (color.isEmpty()) return;
    if (!color.startsWith('#')) {
      QString mapped = colorFromName(normalize(color));
      if (!mapped.isEmpty()) color = mapped;
    }
    applyAccent(color); say("Cor alterada.");
  }
  Q_INVOKABLE void setVoice(QString voice, int rate=-1, int pitch=-1) {
    voice = voice.trimmed(); if (voice.isEmpty()) return;
    if (rate < 0) rate = m_ttsRate;
    if (pitch < 0) pitch = m_ttsPitch;
    applyVoice(voice, rate, pitch); say("Voz alterada.");
  }
  Q_INVOKABLE void setTheme(QString mode) { applyTheme(mode.trimmed()); }

  Q_INVOKABLE QString configJson() { return coreString(matrix_config_get()); }

  Q_INVOKABLE QStringList listApps() {
    QStringList out;
    QDir dir("/usr/share/applications");
    const QFileInfoList files = dir.entryInfoList(QStringList() << "*.desktop", QDir::Files);
    for (const QFileInfo &fi : files) {
      QFile f(fi.filePath());
      if (!f.open(QIODevice::ReadOnly|QIODevice::Text)) continue;
      QString name;
      bool nodisplay=false;
      while(!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.startsWith("Name=") && name.isEmpty()) name = line.mid(5);
        if (line == "NoDisplay=true") nodisplay=true;
      }
      if (!nodisplay && !name.isEmpty()) out << name;
    }
    out.removeDuplicates();
    out.sort(Qt::CaseInsensitive);
    if (out.size() > 200) out = out.mid(0,200);
    return out;
  }

signals:
  void micLevelChanged();
  void partialChanged();
  void voiceStateChanged();
  void voiceReadyChanged();
  void assistantNameChanged();
  void accentChanged();
  void ttsVoiceChanged();
  void busyChanged();
  void lastReplyChanged();
  void metricsChanged();
  void themeModeChanged();
  void heard(QString text);
  void userText(QString text, bool fromVoice);
  void replyReady(QString text);
  void actionLog(QString text);
  void runOutput(QString text);
  void runFinished(int code);
  void wakeDetected();
};

int main(int argc, char *argv[]) {
  QGuiApplication app(argc, argv);
  app.setApplicationName("Matrix");
  app.setOrganizationName("Matrix");
  app.setDesktopFileName("matrix");


  MatrixBridge bridge;

  QQmlApplicationEngine engine;
  engine.rootContext()->setContextProperty("matrix", &bridge);

  const QString appDir = QCoreApplication::applicationDirPath();
  QStringList qmlCandidates;
  qmlCandidates << appDir + "/qml/Main.qml";
  qmlCandidates << appDir + "/../qml/Main.qml";
  qmlCandidates << appDir + "/../share/matrix/qml/Main.qml";
  qmlCandidates << QDir::homePath() + "/.local/share/matrix/qml/Main.qml";
  qmlCandidates << "/usr/local/share/matrix/qml/Main.qml";
  qmlCandidates << "/usr/share/matrix/qml/Main.qml";
  QString qmlPath;
  for (const QString &c : qmlCandidates) { if (QFile::exists(c)) { qmlPath = c; break; } }
  if (qmlPath.isEmpty()) qmlPath = qmlCandidates.first();

  engine.load(QUrl::fromLocalFile(qmlPath));
  if (engine.rootObjects().isEmpty()) return 1;

  // tick metrics
  QTimer timer;
  QObject::connect(&timer, &QTimer::timeout, &bridge, &MatrixBridge::tick);
  timer.start(1000);
  bridge.tick();

  return app.exec();
}

#include "main.moc"
