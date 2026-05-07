# FIAP IoT — Sprint 1: Fundamentos do Ativo e da Base de Dados

Firmware ESP32 + pipeline de ingestão para monitoramento de motor industrial.
Captura três variáveis (temperatura, corrente, vibração), publica via MQTT/TLS
e HTTPS, persiste em Postgres e visualiza com SQL nativo.

---

## 1. Objetivo

Estruturar a base inicial da solução IoT:

- Capturar dados de três variáveis críticas de um ativo (motor industrial)
- Converter para JSON e transmitir via MQTT
- Persistir em base de dados queryável
- Apresentar visualização inicial

Ativo monitorado nesta sprint: **MOTOR-001 — Motor Linha A — Indução
trifásica 3kW — Galpão A**.

---

## 2. Arquitetura

```
┌──────────────────────────┐
│  ESP32 (Wokwi)           │
│  ├─ DHT22       (1-Wire) │
│  ├─ MPU6050     (I²C)    │
│  └─ Potenciômetro (ADC)  │
└─────────────┬────────────┘
              │
              ├── MQTT/TLS:8883 ──▶ HiveMQ Cloud (broker)
              │                          └─ Web Client (depuração)
              │
              └── HTTPS POST ─────▶ n8n (webhook)
                                      │
                                      ▼
                              valida + transforma
                                      │
                                      ▼
                              Supabase Postgres
                                      │
                                      ▼
                              Supabase Studio (charts SQL)
```

Padrão **dual-publish**: o broker MQTT serve como espinha dorsal de
observabilidade (qualquer ferramenta pode subscrever para monitoramento,
alarmes, OTA futuras); o webhook HTTPS é o caminho síncrono de ingestão
para o banco. Em IoT industrial real esse padrão é comum porque cada
protocolo brilha em um cenário diferente — MQTT em redes locais com
muitos dispositivos, HTTPS em integrações cloud-to-cloud.

---

## 3. As três variáveis monitoradas

| Variável | Sensor | Modo de falha que prediz |
|---|---|---|
| Temperatura (°C) | DHT22 | Falha térmica, isolamento de enrolamento, refrigeração comprometida, atrito anômalo em rolamento |
| Corrente (A) | Potenciômetro (proxy de CT) | Resistência mecânica interna (sujeira, rotor parcialmente travado, alinhamento), curto entre espiras |
| Vibração (g) | MPU6050 (acelerômetro 3 eixos) | Desalinhamento de eixo, rotor desbalanceado, rolamento desgastado, fixação solta |

A leitura combinada das três permite **diagnóstico cruzado** — temperatura
alta com corrente normal indica problema externo (calor ambiente);
temperatura alta com corrente alta indica motor sob carga ou resistência
interna; temperatura + corrente + vibração todos elevados indica falha
mecânica em progressão.

Esse é o fundamento para evoluir de **manutenção corretiva** (cara,
imprevisível) para **manutenção preditiva** (programada com base em
tendências históricas).

---

## 4. Hardware

### Componentes simulados no Wokwi

- ESP32 DevKit v1
- DHT22 + resistor pull-up 10 kΩ (linha de dados)
- MPU6050
- Potenciômetro 10 kΩ (representa saída condicionada de sensor de corrente)
- 2× LED 5 mm (verde + vermelho) + resistores 220 Ω

### Pinout

| GPIO | Função | Componente |
|---|---|---|
| D2 | Saída digital | LED heartbeat (verde) |
| D4 | Saída digital | LED alarme (vermelho) |
| D15 | 1-Wire | DHT22 DATA (com pull-up 10 kΩ para 3V3) |
| D21 | I²C SDA | MPU6050 SDA |
| D22 | I²C SCL | MPU6050 SCL |
| D34 | ADC1 (input-only) | Potenciômetro |
| 3V3 | Alimentação | Sensores e pull-up |
| GND.1, GND.2 | Terra | Comum |

### Justificativa das escolhas de pino

- GPIOs 6–11 são reservados para a flash interna do ESP32 (uso quebra o boot)
- GPIOs 1 e 3 são UART0 (Serial Monitor) — também não disponíveis
- GPIOs 34–39 são *input-only* com ADC1 de boa qualidade — D34 é ideal
  para o potenciômetro
- D21 e D22 são os pinos padrão do barramento I²C no ESP32

---

## 5. Contrato de dados

### Tópico MQTT

```
fiap/sprint1/{ASSET_TAG}/telemetry
```

A convenção `org/sprint/asset/sub-topic` permite isolamento por ativo e
roteamento futuro (alarmes, comandos, OTA) sem reestruturar o broker.

### Payload JSON (idêntico para MQTT e HTTPS)

```json
{
  "tag": "MOTOR-001",
  "ts": "2026-05-05T23:11:30Z",
  "temperature": 80.00,
  "current": 1.41,
  "vibration": 0.731
}
```

- `tag`: identificador do ativo, FK contra `public.assets.tag`
- `ts`: ISO 8601 UTC, gerado no ESP32 após sincronização NTP
- `temperature`: graus Celsius (DHT22)
- `current`: amperes (potenciômetro mapeado linearmente para 0–10 A)
- `vibration`: módulo da aceleração em g, descontada gravidade (MPU6050)

Frequência de publicação: **1 Hz**.

### Schema Postgres (Supabase)

```sql
public.assets    (id, tag UNIQUE, name, motor_type, sector, created_at)
public.readings  (id, asset_tag FK, ts, temperature, current, vibration, created_at)
public.readings_last_15min  -- view: select * from readings where ts > now() - interval '15 minutes'
```

---

## 6. Configuração e execução

### Pré-requisitos

- VSCode com extensões **PlatformIO** e **Wokwi**
- Conta HiveMQ Cloud (free tier — TLS porta 8883)
- Projeto Supabase com a migration `supabase/migrations/0001_init.sql`
  aplicada
- n8n (cloud ou self-hosted) com o flow `n8n/sprint1-flow.json` importado
  e ativo

### Setup do firmware

1. Copiar o template de credenciais:

   ```
   cp include/secrets.h.example include/secrets.h
   ```

2. Editar `include/secrets.h` preenchendo:
   - `WIFI_SSID` / `WIFI_PASSWORD` (no Wokwi: `Wokwi-GUEST` / vazio)
   - `MQTT_HOST`, `MQTT_USER`, `MQTT_PASS` (do dashboard HiveMQ)
   - `N8N_WEBHOOK_URL` (Production URL do nó Webhook no n8n)
   - `ASSET_TAG`, `MQTT_TOPIC`, `MQTT_CLIENT_ID`

3. Compilar:

   ```
   pio run
   ```

4. Iniciar simulação no VSCode: command palette → `Wokwi: Start Simulator`.

### Validação end-to-end

- **Wokwi**: LED verde piscando indica que o firmware passou de `setup()`
  para `loop()` e está publicando.
- **HiveMQ Web Client**: subscrição em `fiap/sprint1/+/telemetry` mostra
  os payloads chegando ao broker.
- **n8n**: aba *Executions* registra um insert a cada publicação.
- **Supabase**: `select count(*) from public.readings` cresce continuamente.

---

## 7. Stack adotada vs. referência do curso

A stack do repositório de referência (`norisjunior/FIAP-IoT/IoT-platform`)
usa Docker Compose com Mosquitto + Node-RED + n8n + InfluxDB + Grafana.
Esta entrega substitui pelos equivalentes managed/serverless:

| Camada | Repositório de referência | Adotado nesta sprint | Justificativa |
|---|---|---|---|
| Broker MQTT | Mosquitto (Docker) | HiveMQ Cloud | Managed, TLS gratuito, zero infraestrutura |
| Orquestrador | Node-RED / n8n (Docker) | n8n self-hosted (Easypanel) | Já em uso no fluxo de trabalho do aluno |
| Banco de dados | InfluxDB (Docker) | Supabase Postgres | SQL nativo, RLS, MCP, ecossistema mais amplo |
| Visualização | Grafana (Docker) | Supabase Studio | Chart SQL embutido, sem serviço extra |

Nenhum componente pedagógico do curso foi removido — todos os papéis
(broker, orquestrador, banco time-series, dashboard) continuam presentes,
apenas em variantes managed que reduzem overhead operacional.

---

## 8. Decisões técnicas relevantes

### 8.1 Sensores reais via protocolos nativos

Optou-se por usar três sensores no Wokwi (DHT22, MPU6050, potenciômetro)
em vez de simulação puramente em firmware. Isso garante que o código
exercita 1-Wire, I²C e leitura ADC — exatamente o que rodaria com
hardware físico — e permite manipulação interativa no simulador para
demonstração ao vivo.

### 8.2 Dual-publish (MQTT + HTTPS)

Cada payload é enviado em dois canais paralelos: MQTT para o broker
(observabilidade industrial padrão) e HTTPS direto para o webhook do n8n
(caminho primário de ingestão). Essa decisão isola o caminho de dados
operacional do canal de monitoramento — falha em um não interrompe o
outro.

### 8.3 TLS com `setInsecure()`

Tanto `WiFiClientSecure` para MQTT quanto para HTTPS usam `setInsecure()`
nesta sprint, pulando validação de cadeia de certificado. É um atalho
deliberado de desenvolvimento; em produção seria substituído por
`setCACert(ISRG_ROOT_X1_PEM)` ou pinning específico do broker.

### 8.4 Modelo relacional em duas tabelas

`assets` (metadado raramente alterado) + `readings` (série temporal de
crescimento contínuo) é preferível a uma tabela única gorda. Garante
integridade referencial via FK, viabiliza múltiplos ativos no futuro sem
mudança de schema, e separa cardinalidades muito diferentes para fins de
indexação.

### 8.5 Sincronização NTP

`configTime()` sincroniza o relógio do ESP32 com servidores públicos
(`pool.ntp.org`, `time.google.com`). Cada payload carrega `ts` em ISO 8601
UTC, permitindo ordenação cronológica confiável independente da hora em
que o n8n ou o Postgres processam o registro.

---

## 9. Estrutura do projeto

```
sprint1/
├── firmware/
│   ├── platformio.ini          # libs e build flags
│   ├── diagram.json            # circuito Wokwi
│   ├── wokwi.toml              # caminho do binário
│   ├── include/
│   │   ├── secrets.h.example   # template (versionado)
│   │   └── secrets.h           # credenciais reais (gitignored)
│   ├── src/
│   │   └── main.cpp            # firmware principal
│   └── README.md               # este arquivo
├── supabase/
│   └── migrations/
│       └── 0001_init.sql       # schema + seed do MOTOR-001
└── n8n/
    └── sprint1-flow.json       # workflow exportável
```

---

## 10. Dependências (PlatformIO `lib_deps`)

- `knolleary/PubSubClient` — cliente MQTT
- `bblanchon/ArduinoJson` — serialização JSON
- `adafruit/DHT sensor library` — driver DHT22
- `adafruit/Adafruit Unified Sensor` — abstração comum dos sensores Adafruit
- `adafruit/Adafruit MPU6050` — driver MPU6050

Bibliotecas nativas do framework Arduino-ESP32: `WiFi`, `WiFiClientSecure`,
`HTTPClient`, `Wire`, `time`.

---

## 11. Referências

- ESP32 DevKit v1 — https://docs.espressif.com/projects/arduino-esp32/
- DHT22 datasheet — https://www.adafruit.com/product/385
- MPU6050 datasheet — https://invensense.tdk.com/products/motion-tracking/6-axis/mpu-6050/
- HiveMQ Cloud — https://www.hivemq.com/mqtt-cloud-broker/
- n8n Webhook — https://docs.n8n.io/integrations/builtin/core-nodes/n8n-nodes-base.webhook/
- Supabase — https://supabase.com/docs
- ISO 10816 — referência de zonas de severidade vibracional industrial
