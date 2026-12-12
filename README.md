# Sophia Radar Sentry

Sistema embarcado de detecção de presença humana e vigilância em tempo real construído com **Seeed Studio XIAO ESP32-S3 Sense**, radar de ondas milimétricas **24 GHz (HLK-LD2450)**, display **TFT 2.0" ST7789V** e teclado **M5Stack Unit CardKB v1.1**.

## Hardware Utilizado
- **MCU / Câmera:** Seeed Studio XIAO ESP32-S3 Sense (8 MB PSRAM, 8 MB Flash, câmera OV3660, slot microSD)
- **Base de Prototipagem (opcional):** Seeed Studio Expansion Board Base for XIAO (OLED 0,96", RTC, Buzzer)
- **Display Principal:** TFT LCD 2.0" 240×320 SPI (controlador ST7789V / GMT020-03-SD)
- **Entrada / Controle:** M5Stack Unit CardKB v1.1 (I2C `0x5F`)
- **Sensor de Presença (Fase 2):** Radar 24 GHz Hi-Link HLK-LD2450 (UART)

## Progresso do Desenvolvimento
- [x] **Fase 1:** Estrutura PlatformIO, Display TFT ST7789V, Teclado CardKB e suporte à Expansion Board Base
- [ ] **Fase 2:** Integração do Radar HLK-LD2450 e interface de radar militar em tempo real
- [ ] **Fase 3:** Acionamento da câmera OV3660 e visualização local na tela TFT
- [ ] **Fase 4:** Wi-Fi híbrido (STA/Hotspot/AP) e transmissão ao vivo para navegador no celular
- [ ] **Fase 5:** Gravação no cartão microSD e acabamento final

## Configuração de Credenciais (Segurança)
As credenciais de Wi-Fi são mantidas fora do controle de versão. Na Fase 4, copie `include/secrets.example.h` para `include/secrets.h` (ignorado automaticamente pelo `.gitignore`) ou insira os dados diretamente pelo teclado CardKB.

## Licença
Distribuído sob a licença MIT. Consulte o arquivo `LICENSE` para mais detalhes.