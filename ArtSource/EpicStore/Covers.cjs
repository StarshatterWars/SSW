/* Render the two Epic offer templates with Node and @resvg/resvg-js 2.6.2.
   Usage: run node Covers.cjs here. Source logo and captures remain unchanged. */
const {Resvg}=require('@resvg/resvg-js'), fs=require('node:fs');
const logo='SSW-ProductLogo-960x540.png', raid='01-Orion.jpg';
function panel(file,x,y,w,h,mode='slice'){
  const type=file.endsWith('.png')?'png':'jpeg';
  return '<image x="'+x+'" y="'+y+'" width="'+w+'" height="'+h+'" preserveAspectRatio="xMidYMid '+mode+'" href="data:image/'+type+';base64,'+fs.readFileSync(file).toString('base64')+'"/>';
}
for (const [name,w,h] of [['Landscape',2560,1440],['Portrait',1200,1600]]){
  const wide=w>h, top=wide?20:94, side=wide?640:0, lw=wide?1280:1200;
  const join=wide?738:805;
  const stars=Array.from({length:820},(_,i)=>'<circle cx="'+(w*(1+Math.sin(673*i))/2)+'" cy="'+(h*(1+Math.sin(842*i+3))/2)+'" r="'+(i%8===0?1.7:.8)+'" opacity="'+(.13+.5*(i%13)/13)+'" fill="#c1e5ff"/>').join('');
  const svg=`<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}">
  <defs><linearGradient id="edge"><stop stop-color="#091324"/><stop offset=".5" stop-color="#9cd9ff"/><stop offset="1" stop-color="#091324"/></linearGradient></defs>
  <rect width="100%" height="100%" fill="#000919"/>${stars}
  ${panel(logo,side,top,lw,lw*9/16,'meet')}
  ${panel(raid,wide?0:-215,join,wide?w:1740,h-join)}
  <path d="M0 ${join}H${w}" stroke="url(#edge)" stroke-width="3"/>
  <path d="M${w/2-98} ${join}h196l-14 6h-168z" fill="#c7ecff"/>
  </svg>`;
  const render=width=>new Resvg(svg,{fitTo:{mode:'width',value:width}}).render().asPng();
  fs.writeFileSync('SSW-'+name+'.png',render(w));
  fs.writeFileSync('../../Saved/Store-'+name+'.png',render(wide?600:350));
}
