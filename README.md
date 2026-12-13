# Sophia Radar Sentry

Sistema embarcado de detecção de presença humana, vigilância sob demanda, proteção térmica e gravação de áudio ambiente construído com **Seeed Studio XIAO ESP32-S3 Sense**, radar **24 GHz (HLK-LD2450)**, display **TFT 2.0" ST7789V** e teclado **M5Stack Unit CardKB v1.1**.

## Recursos Principais (v1.1)
- **Radar Militar 24 GHz com Cone Frontal:** rastreamento de até 3 alvos simultâneos; a câmera é ativada somente em detecção frontal acima de 75 cm (`> 0,75 m`, cone ajustável com padrão `±35°`).
- **Câmera OV3660 / OV5640 em Standby Frio + Corte em 1 Toque:** inicia fisicamente desligada para economizar energia e reduzir aquecimento. Pode ser desligada instantaneamente pela tecla **`0`** no CardKB ou pelo botão vermelho **`DESLIGAR CÂMERA`** no painel web.
- **Proteção contra Sobreaquecimento:** monitora a temperatura interna do ESP32-S3, emite aviso em `68 °C`, desliga automaticamente a câmera em `75 °C` (registrando `OVERHEAT` no `events.csv`) e libera a religação abaixo de `65 °C`.
- **Wi-Fi Híbrido (AP Próprio ou STA/Hotspot):** painel web responsivo acessível pelo navegador do celular com radar espelhado, streaming MJPEG sob demanda, nível de microfone e controles completos.
- **MicroSD + Áudio Ambiente (`.WAV`):** grava fotos `/sentry/IMG_XXXX.JPG`, clipes de áudio ambiente `/sentry/AUD_XXXX.WAV` (16 kHz / 16 bits / 5 s) usando o microfone PDM integrado da placa Sense e relatório `/sentry/events.csv`.
- **Base Opcional para Comandos de Voz Offline:** o firmware inclui gancho pronto para modelos TinyML do Edge Impulse (`-DENABLE_VOICE_MODEL=1` no `platformio.ini`), desabilitado por padrão para manter a compilação rápida e o sistema leve.

## Hardware e Pinagem (XIAO ESP32-S3 Sense)
- **I2C (`0x5F` CardKB, `0x3C` OLED Base, `0x51` RTC Base):** `D4` (SDA / GPIO5), `D5` (SCL / GPIO6)
- **SPI Compartilhado (TFT 2.0" ST7789V + MicroSD Sense):** `D8` (SCK / GPIO7), `D9` (MISO / GPIO8), `D10` (MOSI / GPIO9)
- **Controles TFT ST7789V:** `D0` (CS / GPIO1), `D1` (DC / GPIO2), `D2` (RST / GPIO3)
- **MicroSD (Slot da Placa Sense):** `GPIO21` (CS interno; manter vazio o slot SD da Expansion Base)
- **Radar HLK-LD2450 (UART 256000 bps, 5 V):** `D6` (TX / GPIO43 → RX radar), `D7` (RX / GPIO44 → TX radar)
- **Microfone Digital PDM Integrado (Sense):** `GPIO42` (CLK), `GPIO41` (DATA)
- **Buzzer Passivo (Expansion Base):** `D3` (GPIO4)

## Atalhos Rápidos no Unit CardKB v1.1
- **Global (qualquer tela fora da edição Wi-Fi):** **`0`** desliga a câmera imediatamente e desarma o modo automático.
- **Radar:** `C` Ligar Câmera | `A` Armar/Desarmar Sentinela Frontal | `K`/`Espaço` Foto SD | `W` Gravar Áudio 5s (`.WAV`) | `G` AutoFoto SD | `↑/↓` Zona Máx | `←/→` Zona Mín (`≥ 0,75 m`) | `F` Cone Frontal (`±25°` a `±60°`) | `R` Escala | `M` Som | `X` Espelhar X
- **Câmera:** `0` Desligar tudo | `R` Voltar ao Radar (standby frio) | `K`/`Espaço` Foto SD | `W` Áudio 5s | `V` Flip | `H` Espelho | `B` Brilho
- **Wi-Fi/AP:** `F` Buscar redes 2,4 GHz | `1`–`5` Escolher | `S` SSID | `P` Senha | `C` Conectar STA | `A` Modo AP

## Segurança de Credenciais
As credenciais de Wi-Fi ficam armazenadas apenas na memória interna (NVS) do ESP32 ou em `include/secrets.h` (ignorado pelo `.gitignore`), nunca no repositório público.

## Licença
Distribuído sob a licença MIT. Consulte `LICENSE`.