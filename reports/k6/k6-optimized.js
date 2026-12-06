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
  group('Web Login & Assets (Optimized)', function () {
    const responses = http.batch([
      ['GET', `${WEB_BASE}/login.html`],
      ['GET', `${WEB_BASE}/auth.min.js?v=2.0`],
    ]);
    check(responses[0], { 'login.html 200': (r) => r.status === 200 });
    check(responses[1], { 'auth.min.js 200': (r) => r.status === 200 });
  });

  group('Firebase Polling (Optimized Bounded limitToLast=50)', function () {
    const resLogs = http.get(`${DB_BASE}/logs.json?orderBy=%22%24key%22&limitToLast=50`);
    const resStatus = http.get(`${DB_BASE}/device/status.json`);
    check(resLogs, { 'logs bounded 200': (r) => r.status === 200 });
    check(resStatus, { 'device/status.json 200': (r) => r.status === 200 });
  });

  sleep(0.5);
}
