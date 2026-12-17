# Matrix

Assistente de voz AI-first para Linux (estilo visual RDKOS/Aurora), feito em **Rust + QML/Qt6**.

## O que faz
- Ícone circular vivo (orbe) flutuante, sempre no topo.
- Ativado por voz: diga o nome do assistente (padrão: **"Matrix"**) e fale o comando.
- Controla o Linux por voz/texto: abre apps, executa comandos, diagnostica rede/wifi, gerencia pacotes/containers, etc.
- IA nativa via NVIDIA Build (NIM, API OpenAI-compat).
- Personalização por voz (persistente): cor, voz (TTS) e nome do assistente.

## Exemplos de voz
- "Matrix, abra o Podman Desktop"
- "Matrix, crie um container nginx no podman"
- "Matrix, analise meu wifi está lento, descubra o motivo"
- "Matrix, mude a cor para azul"
- "Matrix, mude a voz para feminina"
- "Matrix, seu nome é Jarvis" (depois chame "Jarvis, ...")

## Configuração
```bash
export MATRIX_NVIDIA_API_KEY="nvapi-..."
export MATRIX_NVIDIA_MODEL="meta/llama-3.1-70b-instruct" # opcional
```
Ou em `~/.config/matrix/config.toml`:
```toml
assistant_name = "Matrix"
accent = "#19E28C"
theme_mode = "dark"
tts_voice = "pt-br"
tts_rate = 175
tts_pitch = 50
nvidia_api_key = "nvapi-..."
nvidia_model = "meta/llama-3.1-70b-instruct"
```

## Dependências (runtime)
Qt6 QML/Quick, espeak-ng, python3, pulseaudio-utils (parecord), modelo Vosk em `~/.local/share/matrix/model`.

## Build
```bash
./scripts/build.sh
./scripts/package.sh   # gera .deb e .rpm em dist/
```

## Voz offline (wake word + comando)
Usa Vosk (`voice/matrix_listen.py`). Coloque um modelo Vosk em `~/.local/share/matrix/model`.
Sem o modelo, o app funciona por texto e pela IA.

## Segurança
O assistente pode executar comandos no sistema (incluindo root via pkexec/sudo quando solicitado). Use com consciência.
