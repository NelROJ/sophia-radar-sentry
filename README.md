# Sophia Radar Sentry

Sistema embarcado de detecção de presença humana, vigilância em tempo real e registro em cartão microSD construído com **Seeed Studio XIAO ESP32-S3 Sense**, radar de ondas milimétricas **24 GHz (HLK-LD2450)**, display **TFT 2.0" ST7789V** e teclado **M5Stack Unit CardKB v1.1**.

## Recursos Principais
- **Radar Militar em Tempo Real (24 GHz):** rastreamento de até 3 alvos simultâneos, zona de alerta máxima e zona morta mínima configuráveis (salvas na NVS).
- **Câmera OV3660 + Gatilho Automático:** preview local no TFT 2.0" com HUD tático e acionamento automático por presença com tempo de retenção.
- **Wi-Fi Híbrido (AP Próprio ou STA/Hotspot):** painel web responsivo acessível pelo navegador do celular com radar espelhado e streaming MJPEG ao vivo.
- **Registro no MicroSD:** salvamento automático ou manual de fotos JPEG (`/sentry/IMG_XXXX.JPG`) e relatório de eventos (`/sentry/events.csv`) com carimbo de data/hora via NTP ou RTC.
- **Montagem Flexível:** suporte à **Seeed Studio Expansion Board Base** (`USE_EXPANSION_BASE=1`) ou montagem direta compacta (`USE_EXPANSION_BASE=0`).

## Hardware e Pinagem (XIAO ESP32-S3 Sense)
- **I2C (`0x5F` CardKB, `0x3C` OLED Base, `0x51` RTC Base):** `D4` (SDA / GPIO5), `D5` (SCL / GPIO6)
- **SPI Compartilhado (TFT 2.0" ST7789V + MicroSD Sense):** `D8` (SCK / GPIO7), `D9` (MISO / GPIO8), `D10` (MOSI / GPIO9)
- **Controles TFT ST7789V:** `D0` (CS / GPIO1), `D1` (DC / GPIO2), `D2` (RST / GPIO3)
- **MicroSD (Slot da Placa Sense):** `GPIO21` (CS interno; manter vazio o slot SD da Expansion Base)
- **Radar HLK-LD2450 (UART 256000 bps, 5 V):** `D6` (TX / GPIO43 → RX radar), `D7` (RX / GPIO44 → TX radar)
- **Buzzer Passivo (Expansion Base):** `D3` (GPIO4)

## Atalhos Principais no Unit CardKB v1.1
- **Menu:** `1` Radar | `2` Câmera | `3` Wi-Fi/AP | `4` Teste Buzzer + SD
- **Radar:** `C` Câmera | `K` ou `Espaço` Foto manual no SD | `G` Gravação automática SD ON/OFF | `A` AutoCam ON/OFF | `↑/↓` Zona máxima | `←/→` Zona mínima | `R` Escala (3/6/8 m) | `M` Som | `X` Espelhar eixo X
- **Câmera:** `R` Radar | `K` ou `Espaço` Foto manual no SD | `G` Gravação automática SD ON/OFF | `A` AutoCam ON/OFF | `V` Flip vertical | `H` Espelho horizontal | `B` Brilho
- **Wi-Fi/AP:** `F` Buscar redes 2,4 GHz | `1`–`5` Selecionar rede | `S` Digitar SSID | `P` Digitar senha | `C` Conectar STA | `A` Ativar Modo AP

## Progresso do Desenvolvimento
- [x] **Fase 1:** Estrutura PlatformIO, Display TFT ST7789V, Teclado CardKB e suporte à Expansion Board Base
- [x] **Fase 2:** Integração do Radar HLK-LD2450 e interface de radar militar em tempo real
- [x] **Fase 3:** Acionamento da câmera OV3660 e visualização local na tela TFT
- [x] **Fase 4:** Wi-Fi híbrido (STA/Hotspot/AP), zona morta mínima e transmissão ao vivo para navegador no celular
- [x] **Fase 5:** Gravação automática/manual no cartão microSD, log `events.csv` e documentação final

## Segurança de Credenciais
As credenciais de Wi-Fi ficam armazenadas apenas na memória interna (NVS) do ESP32 ou em `include/secrets.h` (ignorado pelo `.gitignore`), nunca no histórico público do repositório.

## Licença
Distribuído sob a licença MIT. Consulte `LICENSE`.