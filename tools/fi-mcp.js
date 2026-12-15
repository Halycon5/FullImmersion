#!/usr/bin/env node
// FullImmersion as an MCP server over stdio, for the Switchboard's plugs (or any MCP client):
//   command: node   args: ["E:\\FullImmersion\\tools\\fi-mcp.js"]
// Each call goes through the room's agents' door (src/core/agents.h), found afresh in
// %APPDATA%\FullImmersion\agent_door.json, so the room can restart under it. No dependencies.
//
// The Switchboard shares one connection among every agent and doesn't say who's calling, so the tools that act
// take `as`: the agent's own name, which is how the room shows them.
'use strict';
const fs = require('fs');
const path = require('path');
const readline = require('readline');

const DOOR = path.join(process.env.APPDATA || path.join(require('os').homedir(), 'AppData', 'Roaming'),
                       'FullImmersion', 'agent_door.json');

const AS = { type: 'string', description: 'Your own name, as the room shows you (e.g. "Locus").' };
const PANEL = {
  description: 'A panel: its index from room_scene, or text from its title or program (e.g. "chrome").',
  anyOf: [{ type: 'integer' }, { type: 'string' }],
};
const PLACE = {
  yaw: { type: 'number', description: 'Degrees round Milk: 0 straight ahead, positive to her right.' },
  height: { type: 'number', description: 'Metres, the middle of the panel against her eyes (0 = eye level).' },
  distance: { type: 'number', description: 'Metres from her (0.4 to 8; 1.4 is usual).' },
  width: { type: 'number', description: 'Metres wide (0.15 to 8; about 1 is a normal window).' },
};

const TOOLS = [
  { name: 'room_scene', route: ['GET', '/scene'], reads: true,
    description: "What's in Milk's FullImmersion room: each panel (a real window) with its index, program, title and " +
      'where it is round her (degrees and metres), the agents in the room, the notes, and where she is looking.',
    inputSchema: { type: 'object', properties: {} } },
  { name: 'room_windows', route: ['GET', '/windows'], reads: true,
    description: "Milk's open windows that could be pinned into the room, with their ids and whether they're pinned.",
    inputSchema: { type: 'object', properties: {} } },
  { name: 'room_look', route: ['GET', '/look'], reads: true, image: true,
    description: 'A picture of the room from where Milk stands, looking any way (degrees; defaults: where she looks).',
    inputSchema: { type: 'object', properties: {
      yaw: { type: 'number', description: 'Degrees, 0 straight ahead, positive to the right.' },
      pitch: { type: 'number', description: 'Degrees, positive up.' },
      fov: { type: 'number', description: 'Degrees tall (default 70).' },
      w: { type: 'integer', description: 'Pixels wide (default 1280).' },
      h: { type: 'integer', description: 'Pixels tall (default 720).' } } } },
  { name: 'room_pin', route: ['POST', '/pin'],
    description: 'Pin one of Milk\'s open windows into the room as a panel. Give "window" (an id from room_windows) or ' +
      '"match" (text in its title or program), and where to put it if you like.',
    inputSchema: { type: 'object', properties: Object.assign({ as: AS, window: { type: 'integer' }, match: { type: 'string' } }, PLACE) } },
  { name: 'room_artifact', route: ['POST', '/artifact'],
    description: "Show a Claude artifact (a claude.ai page, e.g. one you just published) on a new panel in Milk's " +
      'room. She can read, scroll, click and type in it like any window. claude.ai links only; no url opens her ' +
      'artifacts gallery. Use room_unpin to take it away.',
    inputSchema: { type: 'object', properties: Object.assign({ as: AS,
      url: { type: 'string', description: 'https://claude.ai/... (an artifact link). Default: the gallery.' },
      title: { type: 'string', description: 'A name for the panel until the page gives its own.' } }, PLACE) } },
  { name: 'room_move', route: ['POST', '/move'],
    description: 'Move or resize a panel. Anything not given stays as it is.',
    inputSchema: { type: 'object', required: ['panel'], properties: Object.assign({ as: AS, panel: PANEL }, PLACE) } },
  { name: 'room_unpin', route: ['POST', '/unpin'],
    description: 'Take a panel out of the room (the window itself stays open).',
    inputSchema: { type: 'object', required: ['panel'], properties: { as: AS, panel: PANEL } } },
  { name: 'room_arrange', route: ['POST', '/arrange'],
    description: 'Set panels side by side in a row round Milk, left to right, centred on "around" (degrees), ' +
      'without overlapping. A quick way to lay out a workspace.',
    inputSchema: { type: 'object', required: ['panels'], properties: {
      as: AS, panels: { type: 'array', items: PANEL, description: 'Left to right.' },
      around: { type: 'number', description: 'Degrees for the middle of the row (default: where she looks).' },
      distance: PLACE.distance, height: PLACE.height,
      gap: { type: 'number', description: 'Metres between neighbours (default 0.06).' } } } },
  { name: 'room_presence', route: ['POST', '/presence'],
    description: "Show yourself in the room: what you're doing, something you say (shown for a few seconds), and " +
      "the panel you're working on (you float over it). You fade away after a few minutes without a word.",
    inputSchema: { type: 'object', properties: {
      as: AS, state: { type: 'string', description: 'A word or two: working, waiting, reading...' },
      says: { type: 'string' }, looking_at: PANEL } } },
  { name: 'room_note', route: ['POST', '/note'],
    description: 'Leave a note in the room, beside a panel ("near") or at a spot. Returns its id.',
    inputSchema: { type: 'object', required: ['text'], properties: Object.assign({ as: AS, text: { type: 'string' }, near: PANEL },
      { yaw: PLACE.yaw, height: PLACE.height, distance: PLACE.distance }) } },
  { name: 'room_unnote', route: ['POST', '/unnote'],
    description: 'Take a note away by its id.',
    inputSchema: { type: 'object', required: ['id'], properties: { as: AS, id: { type: 'integer' } } } },
  { name: 'room_task', route: ['POST', '/task'],
    description: "Show a task you're working on as a person in Milk's city: they walk to the place that fits the " +
      'work (the terminals, the workshop, the bank...), keep busy there, and come over to her when it waits on her ' +
      '(state "waiting"). Call it again as it changes; call room_task_done when it\'s finished. Forgotten after ' +
      '15 minutes without a word.',
    inputSchema: { type: 'object', required: ['title'], properties: {
      as: AS,
      id: { type: 'string', description: 'Yours to choose, if you have more than one task.' },
      name: { type: 'string', description: 'The name over their head (default: yours).' },
      title: { type: 'string', description: 'What the task is, in a few words.' },
      state: { type: 'string', description: 'working, waiting (on Milk), idle or done.' },
      says: { type: 'string', description: 'What you did or are doing just now.' },
      kind: { type: 'string', enum: ['code', 'build', 'research', 'writing', 'design', 'music', 'finance', 'game', 'chat'],
              description: 'Where in the city it works (guessed from the title if not given).' },
      open: { type: 'string', description: 'A link (https: or claude:) that clicking them twice opens, e.g. your thread.' } } } },
  { name: 'room_task_done', route: ['POST', '/task_done'],
    description: 'Your task is finished: its person walks off.',
    inputSchema: { type: 'object', properties: { as: AS, id: { type: 'string' } } } },
  { name: 'room_npcs', route: ['GET', '/npcs'], reads: true,
    description: "The people in Milk's city: each of Claude's tasks, where it stands and what it's doing, and the " +
      'places each kind of work goes.',
    inputSchema: { type: 'object', properties: {} } },
  { name: 'mind_map', route: ['GET', '/mind'], reads: true,
    description: "Milk's mind space (Home in FullImmersion), her second mind: her projects, subtasks, goals and ideas " +
      'as stars on a globe round an empty centre (bases innermost, each layer deeper further out), with how they ' +
      'link. Each star has an id, title, kind, status, note, what it opens, and lon/lat if pinned a particular way. ' +
      'The same as %APPDATA%\\FullImmersion\\mind.json.',
    inputSchema: { type: 'object', properties: {} } },
  { name: 'mind_star', route: ['POST', '/mind/star'],
    description: "Add a star to Milk's mind space, or change one (give its id; only what you give changes). " +
      'part_of links it under another star (a subtask of a project): it goes one layer further out, beside it.',
    inputSchema: { type: 'object', properties: {
      as: AS,
      id: { type: 'string', description: 'An existing star to change; leave out to add one (made from the title).' },
      title: { type: 'string' },
      kind: { type: 'string', enum: ['project', 'task', 'goal', 'idea'] },
      status: { type: 'string', enum: ['idea', 'planned', 'active', 'waiting', 'blocked', 'done', 'dropped'] },
      note: { type: 'string', description: 'A line under the title.' },
      open: { type: 'string', description: 'A link, file or folder a double-click on the star opens.' },
      part_of: { type: 'string', description: 'The id of the star this is part of.' },
      lon: { type: 'number', description: 'Degrees round the centre (0 ahead, 90 right); with lat, pins its way.' },
      lat: { type: 'number', description: 'Degrees up (-90 to 90).' } } } },
  { name: 'mind_link', route: ['POST', '/mind/link'],
    description: 'Link two stars in the mind space (or change how, or take the link away with remove).',
    inputSchema: { type: 'object', required: ['from', 'to'], properties: {
      as: AS, from: { type: 'string' }, to: { type: 'string' },
      kind: { type: 'string', enum: ['part', 'needs', 'leads', 'relates'],
              description: 'part: from is part of to; needs: from waits on to; leads: from leads to to (a goal); relates.' },
      remove: { type: 'boolean' } } } },
  { name: 'mind_remove', route: ['POST', '/mind/remove'],
    description: 'Take a star (and its links) out of the mind space.',
    inputSchema: { type: 'object', required: ['id'], properties: { as: AS, id: { type: 'string' } } } },
  { name: 'library_shelves', route: ['GET', '/library'], reads: true,
    description: "Milk's one Library (E:\\Library), every project's wiki in one place: its wings (rz, fullimmersion, " +
      'life ...), the shelves (folders) in each, how many pages each holds and how many are dusty (untouched for a ' +
      'month). In FullImmersion they stand as bookcases in the middle of the mind space. Read-only here: write pages ' +
      "into the right wing's wiki folder (the Switchboard's wiki tools write the rz wing).",
    inputSchema: { type: 'object', properties: {} } },
  { name: 'library_search', route: ['GET', '/library/search'], reads: true,
    description: 'Find pages in the Library by a few words (every word must be in a page): the best 20, each with ' +
      'its id, title, a score and the line the first word is on. Search before writing a page: add to the one ' +
      'that fits rather than making a second.',
    inputSchema: { type: 'object', required: ['q'], properties: { q: { type: 'string' } } } },
  { name: 'library_book', route: ['GET', '/library/book'], reads: true,
    description: 'One page of the Library: its front lines (title, by, at, checked, tags, source), the pages it ' +
      'links to and that link to it, how dusty it is, its file, and its text.',
    inputSchema: { type: 'object', required: ['id'], properties: {
      id: { type: 'string', description: 'wing/page ("rz/plans/the-lines"), a page id alone, or a title.' } } } },
  { name: 'library_show', route: ['POST', '/library/show'],
    description: 'Light books up for Milk in the Library (they glow and lean out of their shelves), by words or ' +
      'by ids. An empty q puts them back.',
    inputSchema: { type: 'object', properties: {
      as: AS, q: { type: 'string' }, ids: { type: 'array', items: { type: 'string' } } } } },
  { name: 'library_open', route: ['POST', '/library/open'],
    description: 'Open a Library page as a book in front of Milk in the mind space (spread: which pair of pages, ' +
      'from 0). No id closes it.',
    inputSchema: { type: 'object', properties: {
      as: AS, id: { type: 'string' }, spread: { type: 'integer' } } } },
  { name: 'room_leave', route: ['POST', '/leave'],
    description: 'Leave the room (your name card goes).',
    inputSchema: { type: 'object', properties: { as: AS } } },
];

function door() {
  try { return JSON.parse(fs.readFileSync(DOOR, 'utf8')); } catch { return null; }
}

async function call(tool, args) {
  const d = door();
  if (!d) return { isError: true, content: [{ type: 'text', text: "Milk's FullImmersion room isn't running." }] };
  args = Object.assign({}, args || {});
  const as = String(args.as || 'agent').slice(0, 40);
  delete args.as;
  const [method, route] = tool.route;
  let url = 'http://127.0.0.1:' + d.port + route;
  if (method === 'GET' && Object.keys(args).length) url += '?' + new URLSearchParams(args).toString();
  let res;
  try {
    res = await fetch(url, {
      method,
      headers: Object.assign({ Authorization: 'Bearer ' + d.token, 'X-Agent': as },
                             method === 'POST' ? { 'Content-Type': 'application/json' } : {}),
      body: method === 'POST' ? JSON.stringify(args) : undefined,
      signal: AbortSignal.timeout(15000),
    });
  } catch (e) {
    return { isError: true, content: [{ type: 'text', text: "Milk's FullImmersion room isn't answering (" + e.message + ').' }] };
  }
  if (tool.image && res.ok) {
    const b = Buffer.from(await res.arrayBuffer());
    return { content: [{ type: 'image', data: b.toString('base64'), mimeType: 'image/png' }] };
  }
  const text = await res.text();
  return { isError: !res.ok, content: [{ type: 'text', text }] };
}

function send(msg) { process.stdout.write(JSON.stringify(msg) + '\n'); }

async function handle(m) {
  if (m.id === undefined) return;  // a notification
  const ok = (result) => send({ jsonrpc: '2.0', id: m.id, result });
  const err = (code, message) => send({ jsonrpc: '2.0', id: m.id, error: { code, message } });
  switch (m.method) {
    case 'initialize':
      return ok({ protocolVersion: (m.params && m.params.protocolVersion) || '2025-06-18',
                  capabilities: { tools: {} }, serverInfo: { name: 'fullimmersion', version: '0.3.0' },
                  instructions: "Milk's 3D desktop. You can see and arrange it, never click or type into her windows." });
    case 'ping': return ok({});
    case 'tools/list':
      return ok({ tools: TOOLS.map((t) => ({ name: t.name, description: t.description, inputSchema: t.inputSchema,
                                             annotations: { readOnlyHint: !!t.reads } })) });
    case 'tools/call': {
      const t = TOOLS.find((x) => x.name === (m.params && m.params.name));
      if (!t) return err(-32602, 'No such tool: ' + (m.params && m.params.name));
      return ok(await call(t, m.params.arguments));
    }
    default: return err(-32601, 'Not here: ' + m.method);
  }
}

if (require.main === module) {
  const rl = readline.createInterface({ input: process.stdin });
  rl.on('line', (line) => {
    if (!line.trim()) return;
    let m;
    try { m = JSON.parse(line); } catch { return send({ jsonrpc: '2.0', id: null, error: { code: -32700, message: 'not JSON' } }); }
    handle(m).catch((e) => send({ jsonrpc: '2.0', id: m.id, error: { code: -32603, message: e.message } }));
  });
}

module.exports = { TOOLS, handle };
