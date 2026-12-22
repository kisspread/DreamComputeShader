// An isolated client for a real UE workspace. Requires a built checkout of dream-mcp.
// node Test-DreamComputeMCP.mjs <dream-mcp> <project.uproject> <engine root> [headless|render] [--joint] [--docs] [--keep-reports]
import { createRequire } from 'node:module';
import path from 'node:path';
import fs from 'node:fs/promises';
import assert from 'node:assert/strict';

const [repo, project, engineRoot, mode='headless', ...opts] = process.argv.slice(2);
assert(repo && project && engineRoot && ['headless','render'].includes(mode), 'Pass the server checkout, .uproject, engine root and mode.');
const require = createRequire(path.resolve(repo, 'package.json'));
const {Client} = require('@modelcontextprotocol/client');
const {StdioClientTransport} = require('@modelcontextprotocol/client/stdio');
const cli = path.resolve(repo, 'dist/cli.js');
const root = path.dirname(path.resolve(project));
const temp=path.join(root,'Intermediate/DreamSource/Compute/MCP');
await fs.mkdir(temp,{recursive:true});
const home=await fs.mkdtemp(path.join(temp,'test-'));
const previewDir=path.join(root,'Saved/DreamMCP/artifacts');
const existingImages=new Set(await fs.readdir(previewDir).catch(e=>{
    if(e.code!=='ENOENT')throw e;
    return [];
}));
const newImages=[];
async function readPreview(result) {
    const relative=result.artifacts[0].path;
    assert.match(relative,/^Saved\/DreamMCP\/artifacts\/compute-[a-f0-9]{32}\.png$/i);
    assert(!existingImages.has(path.basename(relative)), 'Reused preview path');
    const filename=path.join(root,relative);
    const png=await fs.readFile(filename);
    assert(png.length>4096 && png.readUInt32BE(0)===0x89504e47);
    newImages.push({filename,png});
    return png;
}
const client = new Client({ name:'dcs-acceptance',version:'1.0.0' });
const transport = new StdioClientTransport({
    command:process.execPath, args:[cli], cwd:root, stderr:'pipe',
    env:{...process.env,DREAM_MCP_HOME:home,DREAM_MCP_PROJECT:path.resolve(project),DREAM_MCP_START_TIMEOUT_MS:'240000'}
});
let started=false;
let log = '';
transport.stderr?.on('data', b=>{log+=String(b);process.stderr.write(b);});
const file='plugin:Basics/Hello.dcomp';
async function call(name,action,args={},expectOK=true){
    const answer=await client.callTool({name,arguments:{action,args}}, {timeout:360_000});
    const result=answer.structuredContent;
    console.log(name,action,result?.outcome,result?.summary??answer.content?.[0]?.text?.slice(0,240));
    assert(result,JSON.stringify(answer.content?.[0])?.slice(0,800));
    if (expectOK) assert.ok(!answer.isError && result.ok !== false,JSON.stringify(result).slice(0,900));
    else assert.equal(result.ok,false);
    return result;
}
try{
    await client.connect(transport);
    await call('dream_workspace','add',{project:path.resolve(project),engineRoot:path.resolve(engineRoot),mode});
    await call('dream_workspace','use',{project:path.resolve(project)});
    const tools=(await client.listTools()).tools.map(t=>t.name);
    console.log('tools',tools.join(', '));
    assert(tools.includes('dream_compute'));
    if(opts.includes('--joint'))assert(tools.includes('dream_gui')&&tools.includes('dream_shader'));
    const dcs=(a,b,ok)=>call('dream_compute',a,b,ok);
    await dcs('help',{action:'check'});
    await dcs('reference',{});
    if(opts.includes('--docs')) {
        for(const doc of ['1','2','3','4']) {
            const reference=await dcs('reference',{doc,limit:900});
            assert(reference.text.length>100);
        }
    }
    started=true;
    await call('dream_engine','start',{mode});
    const info=await dcs('info');
    assert.equal(info.data.render,mode==='render');
    assert.deepEqual((await dcs('check',{file})).data.pipeline,'Hello');
    const dump=await dcs('dump',{file});
    assert(dump.text.includes('WriteValues'));
    assert.equal((await dcs('lookup',{file,name:'Values'})).data.resources[0].capacity,65);
    assert((await dcs('lookup',{name:'DCS3004'})).text.includes('DCS3004'));
    await dcs('diagnostics',{file});
    const blocked=await dcs('check',{file:'../outside.dcomp'},false);
    assert(blocked.diagnostics.some(d=>d.code==='DCS9002'));
    const discPath=path.join(root,'Saved/DreamMCP/compute.json');
    const discovery=JSON.parse((await fs.readFile(discPath,'utf8')).replace(/^\uFEFF/,''));
    const base='http://127.0.0.1:'+discovery.port+discovery.route;
    const headers={'X-Dream-Token':discovery.token};
    const status=async (suffix,options={})=>(await fetch(base+suffix,options)).status;
    assert.equal(await status('/hello'),401);
    assert.equal(await status('/hello',{headers:{...headers,Origin:'http://localhost'}}),403);
    assert.equal(await status('/hello',{headers}),200);
    const payload={id:'invalid-action',action:'missing-verb',args:{}};
    assert.equal(await status('/call',{method:'POST',headers:{...headers,'Content-Type':'application/json'},body:JSON.stringify(payload)}),404);
    if(opts.includes('--joint')) {
        for(const id of ['gui','shader']){
            const peer=JSON.parse((await fs.readFile(path.join(root,'Saved/DreamMCP/'+id+'.json'),'utf8')).replace(/^\uFEFF/,''));
            assert.equal(peer.pid,discovery.pid);
            assert.equal(peer.port,discovery.port);
            await call('dream_'+id,'info');
        }
    }
    if(mode==='render'){
        const result=await dcs('compile',{file});
        assert.equal(result.data.deviceValidated,true);
        if(!opts.includes('--basic')){
            const check=await dcs('inspect',{file,offset:61,count:4});
            assert.deepEqual(check.data.values,[[122],[124],[126],[128]]);
            const compare=await dcs('compare',{file});
            assert.equal(compare.data.equal,true);
            const image=await dcs('preview',{file:'plugin:Basics/Ripple.dcomp',steps:30});
            assert.equal(image.data.width,256);
            const png=await readPreview(image);
            console.log('image',image.artifacts[0].path,png.length);
            const sample={file:'plugin:Basics/Ripple.dcomp',session:'dcs-smoke'};
            const before=await dcs('reset',sample);
            assert.equal(before.data.ticks,0);
            const next=await dcs('step',{...sample,steps:5,count:1});
            assert.equal(next.data.ticks,5);
            const same=await dcs('inspect',{...sample,count:1});
            assert.equal(next.data.digest,same.data.digest);
            await dcs('inspect',{file,session:sample.session},false);
            const profile=await dcs('profile',{file:'plugin:Basics/Ripple.dcomp',steps:64});
            console.log('timing',JSON.stringify(profile.data));
            assert(profile.data.gpuTimestampAvailable && profile.data.gpuMs>0);
            const plotted=await dcs('preview',{file:'plugin:Crowd.dcomp',resource:'Instances',steps:12});
            await readPreview(plotted);
            console.log('instances',plotted.artifacts[0].path);
            await dcs('step',{file:'plugin:Ground.dcomp'},false);
        }
    }

} finally {
    try { if(started)await call('dream_engine','stop'); }
    finally {await client.close();}
}
assert(!/host pid \d+ exited with (?!0\b)/.test(log), 'Nonzero UE host exit. Inspect logs in '+home);
// A successful tool call can hide a timed-out hello sent before the first UE tick.
const logs=path.join(home,'logs');
const hostLogs=(await fs.readdir(logs)).filter(name=>/-host-\d+\.log$/.test(name));
assert(hostLogs.length, 'Expected an owned host log in '+home);
for (const name of hostLogs) {
    const body=await fs.readFile(path.join(logs,name),'utf8');
    assert(!body.includes('httpserver.socket_send_failure'), 'UE HTTP send failed. Inspect '+path.join(logs,name));
}
if (!opts.includes('--keep-reports')) {
    // Keep unrelated artifacts, modified previews and failed workspaces for inspection.
    for (const {filename,png} of newImages) {
        if ((await fs.lstat(filename)).isFile() && (await fs.readFile(filename)).equals(png))
            await fs.unlink(filename);
    }
    for (const name of hostLogs) await fs.unlink(path.join(logs,name));
    await fs.unlink(path.join(home,'workspaces.json'));
    for (const dir of [logs,path.join(home,'locks'),home]) {
        try { await fs.rmdir(dir); }
        catch (e) { if (!['ENOENT','ENOTEMPTY'].includes(e.code)) throw e; }
    }
}
console.log('PASS',mode,opts.join(' '));
