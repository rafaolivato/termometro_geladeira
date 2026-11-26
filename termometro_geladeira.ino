#include <WiFi.h>
#include <WebServer.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <time.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h> // <-- NOVO: Para conexões HTTPS

const char* ssid = "Diolinda Magrin";
const char* password = "di0linda";

// --- CREDENCIAIS DO TELEGRAM (NOVO) ---
const char* BOT_TOKEN = "8931605617:AAEws62k0jdGIOJ6O0qU1VuP0CBd9tjfaG4";
const char* CHAT_ID = "475042010";

// --- VARIÁVEL DE CONTROLE DE ALERTA (NOVO) ---
// false = está normal (pode alertar se sair da faixa)
// true = já alertou (não envia de novo até voltar ao normal)
bool alertaEnviado = false; 


#define ONE_WIRE_BUS 4
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);

DeviceAddress sensorGeladeira = {0x28, 0x96, 0x01, 0x71, 0x00, 0x00, 0x00, 0xF7};
const char* nomeGeladeira = "Geladeira - Insulina";

WebServer server(80);

// Variáveis para o controle de Mínima e Máxima
float tempAtual = 0.0;
float tempMinima = 99.0;
float tempMaxima = -99.0;
String horaAtual = "00:00";

// Relógio 1: Leitura do sensor
unsigned long ultimaLeitura = 0;
const unsigned long intervaloLeitura = 5000; // Lê o sensor a cada 5 segundos

// Relógio 2: Envio para a nuvem (AQUI ESTAVA O ERRO!)
unsigned long ultimoEnvio = 0;
const unsigned long intervaloEnvio = 300000; // Envia a cada 5 minutos (300.000 ms)
// Dica: Para testar mais rápido, mude para 60000 (1 minuto)

// Rota que entrega os dados
void handleData() {
  // Não lê o sensor aqui. Apenas devolve o que já foi lido no loop().
  String json = "{";
  json += "\"nome\":\"" + String(nomeGeladeira) + "\",";
  json += "\"temp\":" + String(tempAtual, 1) + ",";
  json += "\"min\":" + String(tempMinima, 1) + ",";
  json += "\"max\":" + String(tempMaxima, 1) + ",";
  json += "\"hora\":\"" + horaAtual + "\"";
  json += "}";
  
  server.send(200, "application/json", json);
}

// Rota principal que entrega o Dashboard estilizado
void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Monitoramento de Insulina</title>
  <style>
    body { font-family: Arial, sans-serif; background: #f4f7f6; padding: 20px; text-align: center; }
    .card { background: white; padding: 20px; border-radius: 10px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); max-width: 500px; margin: 0 auto; }
    .temp-atual { font-size: 50px; font-weight: bold; color: #0056b3; margin: 10px 0; }
    table { width: 100%; margin-top: 20px; border-collapse: collapse; }
    th, td { border: 1px solid #ddd; padding: 12px; text-align: center; }
    th { background: #0056b3; color: white; }
    .ok { color: #28a745; font-weight: bold; }
    .alerta { color: #dc3545; font-weight: bold; }
  </style>
</head>
<body>
  <div class="card">
    <h2>Geladeira de Insulina</h2>
    <p>Horário atual: <strong id="hora">--:--</strong></p>
    <div class="temp-atual" id="tempAtual">-- °C</div>
    <div id="status" class="ok">Normal</div>
    
    <table>
      <tr>
        <th>Mínima do Dia</th>
        <th>Máxima do Dia</th>
      </tr>
      <tr>
        <td id="tempMin">-- °C</td>
        <td id="tempMax">-- °C</td>
      </tr>
    </table>
    <p style="font-size:12px; margin-top:15px; color:#777;">Faixa segura: 2.0 °C a 8.0 °C</p>
  </div>

  <script>
    function atualizar() {
      fetch('/data').then(r => r.json()).then(data => {
        document.getElementById('hora').innerText = data.hora;
        document.getElementById('tempAtual').innerText = data.temp.toFixed(1) + ' °C';
        document.getElementById('tempMin').innerText = data.min.toFixed(1) + ' °C';
        document.getElementById('tempMax').innerText = data.max.toFixed(1) + ' °C';
        
        const status = document.getElementById('status');
        if (data.temp === -999) {
          status.innerText = "SEM SENSOR"; status.className = "alerta";
          document.getElementById('tempAtual').innerText = "-- °C";
        } else if (data.temp < 2.0 || data.temp > 8.0) {
          status.innerText = "FORA DA FAIXA"; status.className = "alerta";
        } else {
          status.innerText = "NORMAL"; status.className = "ok";
        }
      });
    }
    setInterval(atualizar, 5000);
    atualizar();
  </script>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}

// Rota temporária para descobrir os endereços ROM dos sensores
void handleRoms() {
  int deviceCount = sensors.getDeviceCount();
  String json = "[";
  for (int i = 0; i < deviceCount; i++) {
    DeviceAddress addr;
    if (sensors.getAddress(addr, i)) {
      String rom = "";
      for (uint8_t j = 0; j < 8; j++) {
        if (addr[j] < 16) rom += "0";
        rom += String(addr[j], HEX);
      }
      rom.toUpperCase();
      
      json += "{\"indice\":" + String(i) + ",\"rom\":\"" + rom + "\"}";
      if (i < deviceCount - 1) json += ",";
    }
  }
  json += "]";
  server.send(200, "application/json", json);
}

// Função de envio para a DigitalOcean
void enviarParaServidor(float tAtual, float tMin, float tMax) {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    
    // URL da sua API na DigitalOcean
    http.begin("https://temp.pharmaflow.tec.br/api/temperatura"); 
    http.addHeader("Content-Type", "application/json");

    // Monta o JSON com os dados (Note que agora usa o nomeGeladeira)
    String json = "{\"geladeira\":\"" + String(nomeGeladeira) + "\",\"temp_atual\":" + String(tAtual, 1) + 
                  ",\"temp_min\":" + String(tMin, 1) + 
                  ",\"temp_max\":" + String(tMax, 1) + "}";

    Serial.print("Enviando para a nuvem: ");
    Serial.println(json);

    int httpResponseCode = http.POST(json);
    
    if (httpResponseCode > 0) {
      Serial.print("Resposta do servidor: ");
      Serial.println(httpResponseCode);
    } else {
      Serial.print("Erro ao enviar: ");
      Serial.println(httpResponseCode);
    }
    http.end();
  } else {
    Serial.println("Wi-Fi desconectado. Não foi possível enviar.");
  }
}

// --- FUNÇÃO PARA ENVIAR MENSAGEM NO TELEGRAM (NOVO) ---
void enviarTelegram(String mensagem) {
  if (WiFi.status() == WL_CONNECTED) {
    WiFiClientSecure *client = new WiFiClientSecure;
    client->setInsecure(); // Para testes

    HTTPClient http;
    String url = "https://api.telegram.org/bot" + String(BOT_TOKEN) + "/sendMessage";
    
    http.begin(*client, url);
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");

    // Formata os dados para o POST
    String dados = "chat_id=" + String(CHAT_ID) + "&text=" + mensagem;
    
    int httpResponseCode = http.POST(dados);
    if (httpResponseCode > 0) {
      Serial.println("Alerta Telegram enviado!");
    } else {
      Serial.print("Erro Telegram: ");
      Serial.println(httpResponseCode);
    }
    http.end();
    delete client;
  }
}

void setup() {
  Serial.begin(115200);
  sensors.begin();

  configTime(-3 * 3600, 0, "pool.ntp.org", "time.nist.gov");

  WiFi.begin(ssid, password);
  Serial.println("Conectando ao WiFi...");

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("");
  Serial.println("WiFi conectado!");
  Serial.print("IP do ESP32: ");
  Serial.println(WiFi.localIP());

  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.on("/roms", handleRoms);
 
  server.begin();
  Serial.println("Servidor iniciado com sucesso.");
}

void loop() {
  server.handleClient(); // Mantém o dashboard local funcionando

  // --- RELÓGIO 1: Ler o sensor a cada 5 segundos ---
  if (millis() - ultimaLeitura >= intervaloLeitura) {
    ultimaLeitura = millis();
    
    sensors.requestTemperatures();
    float leitura = sensors.getTempC(sensorGeladeira);
    
    if (leitura == -127.00 || leitura == 85.00) {
      tempAtual = -999; // Sensor com erro
    } else {
      tempAtual = leitura;
      if (tempAtual < tempMinima) tempMinima = tempAtual;
      if (tempAtual > tempMaxima) tempMaxima = tempAtual;
    }

    // Atualiza a hora
    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
      char buffer[10];
      strftime(buffer, sizeof(buffer), "%H:%M", &timeinfo);
      horaAtual = String(buffer);
    }

    if (tempAtual != -999) { // Só verifica se o sensor está bom
  bool foraDaFaixa = (tempAtual < 2.0 || tempAtual > 8.0);

  // Se está fora da faixa E ainda não avisou
  if (foraDaFaixa && !alertaEnviado) {
    String msg = "🚨 ALERTA: Geladeira fora da faixa!\nTemp: " + String(tempAtual, 1) + "°C\nMin: " + String(tempMinima, 1) + "°C\nMax: " + String(tempMaxima, 1) + "°C";
    enviarTelegram(msg);
    alertaEnviado = true; // Marca que já avisou
  }
  // Se voltou ao normal E já tinha avisado
  else if (!foraDaFaixa && alertaEnviado) {
    String msg = "✅ Geladeira normalizada.\nTemp: " + String(tempAtual, 1) + "°C";
    enviarTelegram(msg);
    alertaEnviado = false; // "Rearma" para o próximo alerta
  }
}
  }



  // --- RELÓGIO 2: Enviar para a nuvem a cada 5 minutos ---
  if (millis() - ultimoEnvio >= intervaloEnvio) {
    ultimoEnvio = millis();
    
    if (tempAtual != -999) { 
      enviarParaServidor(tempAtual, tempMinima, tempMaxima);
    }
  }
}