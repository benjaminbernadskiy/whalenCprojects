const http = require('node:http');
const net = require('node:net');
const fs = require('node:fs');
const path = require('node:path');
const mqtt = require('mqtt');

const mqttPort = Number(process.env.MQTT_PORT || 1883);
const brokerUrl = process.env.MQTT_URL;
const topicRoot = process.env.MQTT_TOPIC_ROOT || 'traffic';
if (!/^[A-Za-z0-9_-]+$/.test(topicRoot) || (brokerUrl && !process.env.MQTT_TOPIC_ROOT)) {
  throw new Error('Set MQTT_TOPIC_ROOT to a unique name using letters, numbers, hyphens, or underscores.');
}
const httpPort = Number(process.env.PORT || 3000);
const page = fs.readFileSync(path.join(__dirname, 'index.html'));
const lights = new Map();
const controllers = new Map();
let subscribed = false;

function connectDashboard(url) {
  const client = mqtt.connect(url);
  client.on('connect', () => {
    client.subscribe([`${topicRoot}/+/+/state`, `${topicRoot}/+/availability`], (error, grants) => {
      subscribed = !error && grants.every(grant => grant.qos < 128);
    });
  });
  client.on('close', () => {
    subscribed = false;
    controllers.clear();
    lights.clear();
  });
  client.on('error', error => console.error('MQTT:', error.message));
  client.on('message', (topic, payload) => {
    const [, controller, name, kind] = topic.split('/');
    const value = payload.toString();
    if (kind === 'state') {
      if (value === '') lights.delete(topic);
      else if (['red', 'yellow', 'green'].includes(value)) {
        lights.set(topic, { controller, name, color: value });
      }
    } else if (name === 'availability') {
      controllers.set(controller, value === 'online');
    }
  });
}

if (brokerUrl) {
  connectDashboard(brokerUrl);
} else {
  const broker = require('aedes')();
  net.createServer(broker.handle).listen(mqttPort, '0.0.0.0', () => {
    console.log(`MQTT broker listening on port ${mqttPort}`);
    connectDashboard(`mqtt://127.0.0.1:${mqttPort}`);
  });
}

http.createServer((request, response) => {
  if (request.method === 'GET' && request.url === '/') {
    response.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    response.end(page);
    return;
  }
  if (request.method === 'GET' && request.url === '/api/lights') {
    const status = Array.from(lights.values(), light => ({
      ...light,
      online: subscribed && controllers.get(light.controller) === true,
    }));
    response.writeHead(200, {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'no-store',
    });
    response.end(JSON.stringify({ subscribed, lights: status }));
    return;
  }
  response.writeHead(404);
  response.end('Not found');
}).listen(httpPort, '0.0.0.0', () => {
  console.log(`Dashboard at http://localhost:${httpPort}`);
});
