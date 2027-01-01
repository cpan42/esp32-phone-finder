// Exercise the embedded page with an in-memory DOM and mocked device transport.
const assert = require('node:assert/strict')
const vm = require('node:vm')
const fs = require('node:fs')
const html = fs.readFileSync('web/index.html','utf8')
const script = html.match(/<script>([\s\S]*)<\/script>/)[1]
function element() {
  const nodes = {}
  return {
    children:[], dataset:{}, classList:{toggle(){}},
    querySelector(key){return nodes[key]??=element()},
    querySelectorAll(){return []},
    replaceChildren(){this.children=[]},
    append(...children){this.children.push(...children)},
    focus(){}, setAttribute(name,value){this[name]=value},
    reset(){}, showModal(){this.open=true}, close(){this.open=false}
  }
}
const elements = Object.fromEntries([...html.matchAll(/ id="(\w+)"/g)].map(m=>[m[1],element()]))
elements.card.content={firstElementChild:{cloneNode:element}}
const state={setup:true,phase:'scanning',online:false,learning:-1,phones:[],revision:1,limit:8,rf:-1}
let request
const ctx=vm.createContext({
  document:{getElementById:id=>elements[id],createElement:element},
  fetch:async(url,opts)=>{
    if(url==='/api/state') return {ok:true,json:async()=>state}
    assert.equal(url,'/api/change')
    request=opts
    return {ok:true,text:async()=>'ok'}
  },
  setTimeout(){},clearTimeout(){},AbortSignal,URLSearchParams,confirm:()=>true
})
vm.runInContext(script, ctx)
async function test(){
  await ctx.poll()
  assert.equal(elements.wifi.hidden,false)
  const network = {ssid:'书房 + 2.4G',rssi:-47,open:false}
  Object.assign(state,{phase:'scanning',networks:[]})
  ctx.render(state)
  assert.equal(elements.rescan.disabled,true)
  assert.equal(elements.nearby.children.length,0)
  state.phase='ready'
  ctx.render(state)
  assert.match(elements.nearby.children[0].textContent,/未发现网络/)
  state.networks=[network]
  ctx.render(state)
  elements.nearby.children[0].onclick()
  assert.equal(elements.wifiPass.required,true)
  elements.wifiPass.value='sample-only'
  ctx.render(state)
  assert.equal(elements.wifiPass.value,'sample-only')
  state.phase='joining'
  ctx.render(state)
  assert.equal(elements.saved.hidden,true)
  assert.equal(elements.network.hidden,true)
  state.phase='failed'
  state.error='认证未通过'
  ctx.render(state)
  assert.equal(elements.network.hidden,false)
  assert.equal(elements.wifiError.textContent,state.error)
  assert.equal(elements.wifiPass.value,'sample-only')
  state.phase='connected'
  state.error=''
  state.address='192.0.2.17'
  state.target=network.ssid
  ctx.render(state)
  assert.equal(elements.saved.hidden,false)
  assert.equal(elements.direct.href,'http://192.0.2.17/')
  assert.equal(elements.wifiPass.value,'')
  Object.assign(state,{setup:false,online:true,ssid:'Test',ip:'192.0.2.1',uptime:200})
  ctx.render(state)
  assert.equal(elements.empty.hidden,false)
  assert.equal(elements.home.hidden,false)
  elements.add.onclick()
  assert.equal(elements.modal.open,true)
  await ctx.change('add',{name:'A',key:'dummy'})
  assert.equal(request.method,'POST')
  assert.equal(request.headers['X-Finder'],'1')
  assert.equal(request.body.get('key'),'dummy')
  assert.equal(elements.modal.open,false)
  state.phones=[{id:0,name:'<b>A</b>',paired:false},{id:1,name:'B',paired:true,result:200,age:2}]
  state.learning=0
  state.seconds=25
  ctx.render(state)
  assert.match(elements.hint.textContent,/25 秒/)
  assert.equal(elements.add.disabled,true)
  assert.equal(elements.list.children[0].querySelector('h2').textContent,'<b>A</b>')
  assert.match(elements.list.children[1].querySelector('.result').textContent,/Bark 已受理/)
  state.learning=-1
  state.phones[0].paired=true
  state.phones[0].result=-1
  ctx.render(state)
  assert.equal(elements.pair.hidden,true)
  assert.equal(elements.list.children[0].querySelector('.binding').dataset.op,'unbind')
  assert.match(elements.list.children[0].querySelector('.result').textContent,/TLS/)
  state.phones=[]
  ctx.render(state)
  assert.equal(elements.list.children.length,0)
  assert.equal(elements.empty.hidden,false)
  console.log('UI smoke test passed')
}
test().catch(error=>{console.error(error);process.exitCode=1})
