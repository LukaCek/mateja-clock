#!/usr/bin/env node
// Real HTTP gzip body, not CDP's already content-decoded fulfillment.
import fs from 'node:fs/promises';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawn} from 'node:child_process';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'../..');
const gzip=await fs.readFile(path.join(root,'assets/amr_codec.js.gz'));
const profile=await fs.mkdtemp(path.join(os.tmpdir(),'mateja-amr-http-'));
const csp="default-src 'none'; style-src 'unsafe-inline'; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'; media-src blob:; img-src blob:; form-action 'self'; frame-ancestors 'none'; base-uri 'none'";
let served=0,unexpected=0;
const server=http.createServer((req,res)=>{
 if(req.url==='/'){res.writeHead(200,{'Content-Type':'text/html; charset=utf-8','Content-Security-Policy':csp,'Cache-Control':'no-store'});res.end('<!doctype html><meta charset=utf-8><script type=module src="/test.js"></script><p id="result">pending</p>');}
 else if(req.url==='/test.js'){res.writeHead(200,{'Content-Type':'text/javascript; charset=utf-8'});res.end("import {decodeRecorderAmr} from '/amr-codec.js'; try{const a=new Uint8Array([35,33,65,77,82,10,4,...Array(12).fill(0)]),d=await decodeRecorderAmr(a.buffer,2377);document.querySelector('#result').textContent=d.sampleRate===8000&&d.samples.length===160?'PASS':'FAIL';}catch(e){document.querySelector('#result').textContent=e.message;}");}
 else if(req.url==='/amr-codec.js'){served++;res.writeHead(200,{'Content-Type':'text/javascript; charset=utf-8','Content-Encoding':'gzip','Content-Length':String(gzip.length),'Cache-Control':'no-store','X-Content-Type-Options':'nosniff','Connection':'close'});for(let n=0;n<gzip.length;n+=1024)res.write(gzip.subarray(n,n+1024));res.end();}
 else if(req.url==='/favicon.ico'){res.writeHead(204);res.end();}
 else{unexpected++;res.writeHead(404);res.end();}
});
await new Promise(r=>server.listen(0,'127.0.0.1',r));
const chrome=spawn(process.env.CHROMIUM||'/usr/bin/chromium',['--headless=new','--remote-debugging-pipe','--no-sandbox','--disable-gpu','--disable-background-networking','--disable-component-update','--disable-sync','--no-first-run','--no-default-browser-check','--no-proxy-server','--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1','--disable-extensions','--user-data-dir='+profile,'about:blank'],{stdio:['ignore','ignore','ignore','pipe','pipe']});
let id=0,buf='';const calls=new Map();
chrome.stdio[4].on('data',d=>{buf+=d.toString();let i;while((i=buf.indexOf('\0'))>=0){const s=buf.slice(0,i);buf=buf.slice(i+1);if(!s)continue;const m=JSON.parse(s);if(calls.has(m.id)){const c=calls.get(m.id);calls.delete(m.id);clearTimeout(c.timer);m.error?c.reject(Error(JSON.stringify(m.error))):c.resolve(m.result);}}});
function cdp(method,params={},sessionId){return new Promise((resolve,reject)=>{const n=++id,timer=setTimeout(()=>reject(Error(method+' timeout')),15000);calls.set(n,{resolve,reject,timer});chrome.stdio[3].write(JSON.stringify({id:n,method,params,...(sessionId?{sessionId}:{})})+'\0');});}
try{
 const {targetId}=await cdp('Target.createTarget',{url:'about:blank'}),{sessionId}=await cdp('Target.attachToTarget',{targetId,flatten:true});
 await cdp('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/'},sessionId);
 let result;for(let i=0;i<100;i++){result=(await cdp('Runtime.evaluate',{expression:"document.querySelector('#result')?.textContent",returnByValue:true},sessionId)).result.value;if(result&&result!=='pending')break;await new Promise(r=>setTimeout(r,100));}
 console.log(JSON.stringify({result,served,unexpected,bytes:gzip.length}));if(result!=='PASS'||served!==1||unexpected)process.exitCode=1;
}finally{await cdp('Browser.close').catch(()=>{});if(chrome.exitCode===null){const exited=new Promise(r=>chrome.once('exit',r));chrome.kill();await Promise.race([exited,new Promise(r=>setTimeout(r,2000))]);}server.close();await fs.rm(profile,{recursive:true,force:true,maxRetries:5,retryDelay:200});}
