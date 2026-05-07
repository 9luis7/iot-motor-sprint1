# FIAP IoT — Sprint 1

Monitoramento de motor industrial (MOTOR-001) com ESP32 + Wokwi, ingestão
via MQTT/TLS (HiveMQ Cloud) e HTTPS (n8n), persistência em Supabase
Postgres e visualização SQL nativa.

> **Documentação completa, arquitetura, pinout e decisões técnicas:**
> [`firmware/README.md`](firmware/README.md)

---

## Estrutura

```
sprint1/
├── firmware/        # ESP32 (PlatformIO + Wokwi)
│   ├── src/main.cpp
│   ├── include/secrets.h.example
│   ├── platformio.ini
│   ├── diagram.json
│   └── wokwi.toml
├── n8n/             # Workflow de ingestão (Webhook → Supabase)
│   └── sprint1-flow.json
└── supabase/        # Schema + seed do banco
    └── migrations/0001_init.sql
```

## Stack

| Camada | Serviço |
|---|---|
| Firmware | ESP32 DevKit v1 (Arduino-ESP32 via PlatformIO) |
| Simulador | Wokwi (extensão VSCode) |
| Broker MQTT | HiveMQ Cloud (free tier, TLS:8883) |
| Orquestração | n8n (Webhook → Validate → Supabase Insert) |
| Banco | Supabase Postgres |
| Visualização | Supabase Studio (charts SQL) |

## Setup rápido

1. **Firmware** — copie `firmware/include/secrets.h.example` para
   `firmware/include/secrets.h` e preencha as credenciais.
2. **Supabase** — aplique `supabase/migrations/0001_init.sql` via
   Studio ou `supabase db push`.
3. **n8n** — importe `n8n/sprint1-flow.json`, configure a credencial
   Supabase, ative o workflow, copie a Production URL do nó Webhook
   para `N8N_WEBHOOK_URL` em `secrets.h`.
4. **Simulação** — em VSCode, `pio run` e depois
   `Wokwi: Start Simulator`.

## Segurança

- `secrets.h` (em qualquer caminho) e `.env` são gitignored.
- Apenas `secrets.h.example` (template) é versionado.
- Use credenciais distintas para dev / produção; rotacione caso suspeite
  de exposição.

## Licença

MIT — veja [`LICENSE`](LICENSE).
