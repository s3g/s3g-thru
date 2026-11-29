// Trigger destinations sample the eight-slot pool at each new hit. Their IDs
// are appended to the existing catalog; stored routes and manual locks stay put.
static int sequenceLfoField(const char* key) {
  const char* keys[]{"seq_slice","seq_note","seq_vel","seq_trig_time_ms","seq_trig_gate"};
  for(int i=0;i<5;++i)if(!std::strcmp(key,keys[i]))return i;
  return -1;
}
static constexpr int sequenceLfoFirst=301;
bool sequenceLfoAvailable(int part,int field) const {
  if(!sequenceMode()||part<0||part>=4||field<0||field>=5)return false;
  if(field==0&&controlLfoProgram(part).algorithm!=Engine::PlaybackAlgorithm::slices)return false;
  const auto& lane=(sequenceRunning()?sequencePlayback:sequenceLive).tracks[part];
  return field<3||(field==3?lane.timeMode:!lane.timeMode);
}
bool sequenceLfoMotion(int part,int field,s3g_thru_lfo::Modulation& m) const {
  if(!controlLfoRouted||!sequenceLfoAvailable(part,field))return false;
  const int id=sequenceLfoFirst+field;
  const int algorithm=int(controlLfoProgram(part).algorithm);
  m=controlLfoModulation(part,id,algorithm);
  if(!m.routed)return false;
  bool moving=std::abs(m.base)>1e-8f||std::abs(m.automatic)>1e-8f||m.span>1e-8f;
  for(const auto& r:controlLfoRuntime)if(r.spanEnvelope>1e-8f)
    for(const auto& route:r.routes)if(route.id.part==part&&route.id.dest==id
        &&(route.id.engine<0||route.id.engine==algorithm))moving=true;
  return moving;
}
float sequenceLfoValue(int part,int field,float base,int slices=0,bool* active=nullptr) const {
  if(active)*active=false;
  s3g_thru_lfo::Modulation m;if(!sequenceLfoMotion(part,field,m))return base;
  const int id=sequenceLfoFirst+field;
  auto d=s3g_thru_lfo::destinations[id];
  if(field==0){if(slices<=0||base<1||base>slices)return base;d.high=float(slices);}
  const int root=settingsForPart(part).root;
  if(field==1){d.low=float(std::max(-48,-root));d.high=float(std::min(48,127-root));}
  float value=s3g_thru_lfo::mapped(d,base,m);
  if(field<3)value=std::round(value);
  if(field==1&&(sequenceRunning()?sequencePlayback:sequenceLive).tracks[part].scaleEntry){
    const auto& scale=kScaleDefinitions[std::size_t(settingsForPart(part).scale)];
    int best=int(base),distance=200;
    for(int note=int(d.low);note<=int(d.high);++note)for(std::size_t i=0;i<scale.count;++i)
      if((note+120)%12==scale.intervals[i]&&std::abs(note-int(value))<distance){best=note;distance=std::abs(note-int(value));}
    value=float(best);
  }
  if(active)*active=true;
  return value;
}
float sequenceLfoBase(int part,int row,int child,int field,int* count=nullptr) const {
  if(count)*count=0;
  if(part<0||part>=4||row<0||row>=32||child<0||child>8)return 0;
  const auto& pattern=sequenceRunning()?sequencePlayback:sequenceLive;
  const auto& lane=pattern.tracks[part];const auto& trig=lane.trigs[row];
  if(child>trig.count)return 0;
  if(field==0){const auto info=sequenceSliceSelection(part,row,child,pattern);if(count)*count=info.valid?info.count:0;return float(info.number);}
  if(field==1)return s3g_thru_sequence::resolve(lane,trig,child-1,1,0);
  if(field==2)return s3g_thru_sequence::resolve(lane,trig,child-1,2,lane.velocity);
  return field==3?s3g_thru_sequence::resolveTime(lane,trig,child-1):s3g_thru_sequence::resolve(lane,trig,child-1,3,lane.gate);
}
bool sequenceLfoReadout(int part,int row,int child,const char* key,float& value) const {
  const int field=sequenceLfoField(key);if(!sequenceLfoAvailable(part,field)||row<0||row>=32||child<0||child>(sequenceRunning()?sequencePlayback:sequenceLive).tracks[part].trigs[row].count)return false;
  int count=0;const float base=sequenceLfoBase(part,row,child,field,&count);bool active=false;
  value=sequenceLfoValue(part,field,base,count,&active);return active;
}
