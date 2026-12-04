import http from 'k6/http';
import { check, sleep, group } from 'k6';

export const options = {
  stages: [
    { duration: '5s', target: 5 },
    { duration: '10s', target: 10 },
    { duration: '5s', target: 0 },
  ],
  thresholds: {
    http_req_failed: ['rate<0.05'],
  },
};

const WEB_BASE = 'https://stockflow.my.id';
const DB_BASE = 'https://stockflow-iot-default-rtdb.asia-southeast1.firebasedatabase.app';

export default function () {
  group('Web Login & Assets (Baseline)', function () {
    const responses = http.batch([
      ['GET', `${WEB_BASE}/login.html`],
      ['GET', `${WEB_BASE}/style.css?v=1.4`],
      ['GET', `${WEB_BASE}/auth.js?v=1.4`],
    ]);
    check(responses[0], { 'login.html 200': (r) => r.status === 200 });
    check(responses[1], { 'style.css 200': (r) => r.status === 200 });
    check(responses[2], { 'auth.js 200': (r) => r.status === 200 });
  });

  group('Firebase Polling (Baseline Unbounded)', function () {
    const resLogs = http.get(`${DB_BASE}/logs.json`);
    const resStatus = http.get(`${DB_BASE}/device/status.json`);
    check(resLogs, { 'logs.json 200': (r) => r.status === 200 });
    check(resStatus, { 'device/status.json 200': (r) => r.status === 200 });
  });

  sleep(0.5);
}
