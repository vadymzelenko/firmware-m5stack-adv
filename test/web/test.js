// Drives the WebUI page as a phone against the mock device. SHOTS=dir saves screenshots.
const {chromium, devices} = require('playwright'), assert = require('assert'), fs = require('fs'), os = require('os'), path = require('path');
const mock = require('./mock');
(async () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'web-'));
  for (const d of ['sd/music/Кино', 'sd/notes', 'sd/BruceIR', 'littlefs']) fs.mkdirSync(path.join(root, d), {recursive: true});
  const w = (p, t) => fs.writeFileSync(path.join(root, p), t), r = p => fs.readFileSync(path.join(root, p), 'utf8'), has = p => fs.existsSync(path.join(root, p));
  w('sd/plan.txt', 'hello'); w('sd/photo.jpg', 'x'.repeat(250000)); w('sd/notes/Тренировка.txt', 'Разминка 10 минут\n5 км бегом');
  w('sd/<img src=x onerror=alert(1)>.txt', 'xss');
  for (const n of [10, 2, 1]) w(`sd/music/Track ${n}.mp3`, 'x'.repeat(n * 100000));
  const text = (x, y, s, fg, t) => { const T = Buffer.from(t), b = Buffer.alloc(13 + T.length); b[0] = 0xaa; b[1] = b.length; b[2] = 16; [x, y, s, fg, 0].forEach((v, i) => b.writeUInt16BE(v, 3 + i * 2)); T.copy(b, 13); return b; };
  const rect = (x, y, wd, h, c) => { const b = Buffer.alloc(13); b[0] = 0xaa; b[1] = 13; b[2] = 2; [x, y, wd, h, c].forEach((v, i) => b.writeUInt16BE(v, 3 + i * 2)); return b; };
  const dev = await mock(root, {screen: Buffer.concat([Buffer.from([0xaa, 8, 99, 0, 240, 0, 135, 1]), rect(0, 0, 240, 16, 0x3186), text(4, 4, 1, 0xffff, 'Музыка / Music'), text(20, 50, 2, 0xfd20, 'Shuffle')])});
  const browser = await chromium.launch(), shots = process.env.SHOTS;
  const ctx = await browser.newContext({...devices['iPhone 13'], defaultBrowserType: undefined, locale: 'ru-RU', acceptDownloads: true});
  const pg = await ctx.newPage(), errors = [];
  pg.on('pageerror', e => errors.push(e.message));
  pg.setDefaultTimeout(5000);
  const shot = n => shots && pg.screenshot({path: `${shots}/web-${n}.png`});
  const rows = id => pg.$$eval(`#${id} .row span`, a => a.map(e => e.textContent));
  const upload = files => pg.setInputFiles('#pick', files);

  await pg.goto(dev.url);
  await shot('login');
  await pg.fill('[name=username]', 'admin'); await pg.fill('[name=password]', 'wrong'); await pg.click('button');
  assert(await pg.isVisible('#error'));
  await pg.goto(dev.url + '/?k=KEY');
  await pg.waitForSelector('#flist .row');
  assert.deepEqual((await rows('flist')).slice(0, 3), ['BruceIR', 'music', 'notes']);
  await shot('files');

  await pg.click('#places button:nth-child(2)');
  await pg.waitForFunction(() => document.querySelectorAll('#flist .row').length == 5);
  assert.deepEqual(await rows('flist'), ['..', 'Кино', 'Track 1.mp3', 'Track 2.mp3', 'Track 10.mp3']);

  // Several files, one of them fails and is sent again
  dev.state.slow = 150; dev.state.failUpload = true;
  await upload([{name: 'a.mp3', mimeType: 'audio/mpeg', buffer: Buffer.alloc(3e6, 1)}, {name: 'Песня: "x".mp3', mimeType: 'audio/mpeg', buffer: Buffer.alloc(2e6, 2)}, {name: 'text=1.txt', mimeType: 'text/plain', buffer: Buffer.from('a=b')}]);
  await pg.waitForFunction(() => document.querySelectorAll('.job').length == 3);
  await shot('upload');
  await pg.waitForFunction(() => document.querySelector('#qbtn').textContent == 'Повторить');
  await shot('upload-failed');
  assert(!has('sd/music/a.mp3'));
  await pg.click('#qbtn');
  await pg.waitForFunction(() => document.querySelector('#qbtn').textContent == 'Скрыть');
  assert.equal(fs.statSync(path.join(root, 'sd/music/a.mp3')).size, 3e6);
  assert.equal(fs.statSync(path.join(root, 'sd/music/Песня_ _x_.mp3')).size, 2e6);
  assert.equal(r('sd/music/text=1.txt'), 'a=b');
  await pg.click('#qbtn');
  dev.state.slow = 0;
  dev.state.freeBytes = 10;
  await upload([{name: 'big.bin', mimeType: 'x/y', buffer: Buffer.alloc(1000)}]);
  await pg.waitForFunction(() => /Не хватит места/.test(document.querySelector('#toast').textContent));
  dev.state.freeBytes = 1e9;

  // Actions
  await pg.click('text=Track 2.mp3');
  await shot('actions');
  const dl = pg.waitForEvent('download');
  await pg.click('text=Скачать');
  assert.equal((await dl).suggestedFilename(), 'Track 2.mp3');
  await pg.waitForFunction(() => !document.querySelector('#sheet').open);
  await pg.click('text=Track 2.mp3'); await pg.click('text=Переименовать');
  await pg.fill('#sheet input', 'Второй.mp3'); await pg.click('#sheet .primary');
  await pg.waitForSelector('text=Второй.mp3');
  await pg.click('text=Второй.mp3'); await pg.click('text=Переместить');
  await pg.fill('#sheet input', '/new/run'); await pg.click('#sheet .primary');
  await pg.waitForFunction(() => !document.body.textContent.includes('Второй.mp3'));
  assert(has('sd/new/run/Второй.mp3'));
  await pg.click('text=Track 10.mp3'); await pg.click('text=Удалить');
  await shot('delete');
  await pg.click('#sheet >> text=Отмена'); assert(has('sd/music/Track 10.mp3'));
  await pg.click('text=Track 10.mp3'); await pg.click('text=Удалить'); await pg.click('#sheet .danger');
  await pg.waitForFunction(() => !document.body.textContent.includes('Track 10.mp3'));
  assert(!has('sd/music/Track 10.mp3'));
  await pg.click('#mkdir'); await pg.fill('#sheet input', 'Рок'); await pg.click('#sheet .primary');
  await pg.waitForSelector('text=Папка пуста');
  assert(has('sd/music/Рок'));

  // Notes
  await pg.click('[data-tab=notes]'); await pg.waitForSelector('#nlist .row');
  assert.deepEqual(await rows('nlist'), ['Тренировка']);
  await shot('notes');
  await pg.click('#nlist .row');
  await pg.waitForFunction(() => document.querySelector('#text').value.startsWith('Разминка'));
  await pg.fill('#text', 'Новый план\nрастяжка'); await shot('editor');
  await pg.goBack(); await pg.waitForSelector('text=несохранённые'); await shot('leave');
  await pg.click('#sheet >> text=Сохранить');
  await pg.waitForFunction(() => document.querySelector('#editor').hidden);
  assert.equal(r('sd/notes/Тренировка.txt'), 'Новый план\nрастяжка');
  await pg.click('#newnote'); await pg.fill('#text', 'Купить воду\nи бананы'); await pg.click('#esave');
  await pg.waitForFunction(() => document.querySelector('#title').value == 'Купить воду');
  await pg.fill('#title', 'Покупки'); await pg.click('#esave');
  await pg.waitForFunction(() => document.querySelector('#toast').textContent == 'Сохранено' && !document.querySelector('#toast').hidden);
  await pg.click('#eback'); await pg.waitForSelector('#nlist >> text=Покупки');
  assert(has('sd/notes/Покупки.txt') && !has('sd/notes/Купить воду.txt'));

  await pg.click('[data-tab=screen]'); await pg.waitForTimeout(400); await pg.click('[data-nav=down]'); await shot('screen');
  await pg.click('[data-tab=system]'); await pg.waitForSelector('#info .job'); await shot('system');
  assert(dev.state.commands.includes('nav down'));
  // Nothing sticks out sideways, even on a narrow phone
  for (const width of [320, 390, 1000]) {
    await pg.setViewportSize({width, height: 700});
    for (const tab of ['files', 'notes', 'screen', 'system']) {
      await pg.click(`[data-tab=${tab}]`);
      assert(await pg.evaluate(() => document.documentElement.scrollWidth <= innerWidth), `${tab} overflows at ${width}`);
    }
  }
  assert.deepEqual(errors, []);
  await browser.close(); dev.close();
  fs.rmSync(root, {recursive: true});
  console.log('web: all passed');
})().catch(e => { console.error(e); process.exit(1); });
