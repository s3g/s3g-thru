void testSynthDrumAudition() {
  using namespace s3g_thru_synth;
  auto t = std::make_unique<ThruInstance>();
  assert(t->prepare(nullptr));t->stopBackgroundWork();
  setParam(t.get(),"synth_open","1");
  t->previewLevel=t->previewLevelState=.7f;
  const auto reset = [&](Audio audio){
    assert(t->synthWorker->state.load()==Worker::idle);
    t->synthWorker->audio[0]=std::move(audio);t->synthRecipe=t->synthWorker->audio[0].recipe;
    t->synthActive=0;t->synthFade=-1;t->synthFadeRemaining=0;
    t->synthPreviewWanted=false;t->synthPreviewGain=0;t->synthPosition=0;
  };
  const auto capture = [&](std::size_t blocks){
    std::vector<float> left,right;std::size_t start=std::size_t(-1);
    for(std::size_t b=0;b<blocks;++b){
      const auto before=t->synthPosition;renderSplit(*t,1);
      if(before==0&&t->synthPosition>0)start=left.size()+kBlockFrames-t->synthPosition;
      left.insert(left.end(),t->directPreview[0].begin(),t->directPreview[0].begin()+kBlockFrames);
      right.insert(right.end(),t->directPreview[1].begin(),t->directPreview[1].begin()+kBlockFrames);
    }
    return std::make_tuple(std::move(left),std::move(right),start);
  };
  for(int model=0;model<drumModelCount+wtModelCount+1;++model){
    Recipe r;initializeGenerator(r,model<drumModelCount?drum:model<drumModelCount+wtModelCount?wtDrum:fmDrum);if(model<drumModelCount)initializeDrumModel(r,model);else if(model<drumModelCount+wtModelCount)initializeWtDrumModel(r,model-drumModelCount);
    r.v[length]=.18f;r.v[attack]=0;r.v[release]=2;r.v[width]=1;
    Audio source;assert(render(r,t->sampleRate,source,[]{return false;},[](unsigned){}));
    reset(source);const auto expectedFrames=source.left.size();
    setParam(t.get(),"synth_preview","1");
    auto [left,right,start]=capture((expectedFrames+std::size_t(t->sampleRate*.03f))/kBlockFrames+2);
    assert(start>=std::size_t(t->sampleRate*.008f)-2&&start<=std::size_t(t->sampleRate*.008f)+2);
    assert(start+expectedFrames<=left.size());
    for(std::size_t i=0;i<start;++i)assert(left[i]==0&&right[i]==0);
    double wantedPower=0,heardPower=0;
    for(std::size_t i=0;i<expectedFrames;++i){
      assert(std::abs(left[start+i]-source.left[i]*.7f)<1e-6f);
      assert(std::abs(right[start+i]-source.right[i]*.7f)<1e-6f);
      wantedPower+=double(source.left[i]*.7f)*(source.left[i]*.7f);
      heardPower+=double(left[start+i])*left[start+i];
    }
    assert(wantedPower>0&&std::abs(heardPower-wantedPower)<wantedPower*1e-5);
    assert(t->synthWorker->audio[0].left==source.left&&t->synthWorker->audio[0].right==source.right);
    // Cancelling inside the silent route ramp must not emit a partial hit.
    reset(source);setParam(t.get(),"synth_preview","1");
    capture(1);assert(t->synthPosition==0);
    setParam(t.get(),"synth_preview","0");
    auto [cancelL,cancelR,cancelStart]=capture(8);
    assert(cancelStart==std::size_t(-1)&&t->synthPosition==0&&t->synthPreviewGain==0);
    for(float value:cancelL)assert(value==0);for(float value:cancelR)assert(value==0);
    // Restarting before the old audition fades out retires its tail, then
    // starts the new attack at full route gain, without altering the WAV.
    reset(source);setParam(t.get(),"synth_preview","1");capture(8);
    setParam(t.get(),"synth_preview","0");capture(1);
    setParam(t.get(),"synth_preview","1");
    auto [againL,againR,againStart]=capture(25);
    assert(againStart>=std::size_t(t->sampleRate*.012f)-2&&againStart<=std::size_t(t->sampleRate*.012f)+2);
    for(std::size_t i=0;i<std::min(expectedFrames,againL.size()-againStart);++i){
      assert(std::abs(againL[againStart+i]-source.left[i]*.7f)<1e-6f);
      assert(std::abs(againR[againStart+i]-source.right[i]*.7f)<1e-6f);
    }
    setParam(t.get(),"synth_preview","0");capture(8);
  }
  // Continuous loops and other generators retain their gradual onset.
  for(int type:{wave,drum}){
    Audio a;initializeGenerator(a.recipe,type);a.recipe.v[loop]=1;
    a.left.assign(2048,.2f);a.right=a.left;reset(a);
    setParam(t.get(),"synth_preview","1");auto [l,rr,start]=capture(1);
    assert(start==0&&t->synthPosition==kBlockFrames&&l.front()>0&&l.front()<.001f&&l==rr);
    setParam(t.get(),"panic","1");capture(8);assert(!t->synthPreviewWanted&&t->synthPreviewGain==0);
  }
  std::puts("Synth Drum audition: eleven legacy Drum, six WT Drum and independent FM Drum starts retain exact file attack/body/stereo and peak through the real render route; silent pre-roll, early cancel, tail-safe restart, unchanged WAVs, loop onset and Panic: PASS");
}
void testSynthBuildersNative() {
  using namespace s3g_thru_synth;
  char dir[]="/tmp/thru-builder-native.XXXXXX";assert(mkdtemp(dir));
  auto t=std::make_unique<ThruInstance>();assert(t->prepare(dir));t->stopBackgroundWork();
  assert(t->persistencePath("captures/Synths",t->synthDirectory.data(),t->synthDirectory.size()));
  const std::string path=std::string(dir)+"/input\"quoted.wav";
  std::vector<float> left(22050),right(left.size());for(std::size_t i=0;i<left.size();++i){left[i]=.2f*std::sin(i*.05f);right[i]=-.8f*left[i];}
  assert(ThruInstance::writeStereoWavFile(left.data(),right.data(),left.size(),44100,path.c_str(),(path+".tmp").c_str(),true));
  setParam(t.get(),"synth_open","1");setParam(t.get(),"synth_type","18");setParam(t.get(),"synth_build_input_file",path.c_str());setParam(t.get(),"synth_build","0,8");
  assert(t->synthWorker->state.load()==Worker::idle&&!t->synthWantsRender);
  setParam(t.get(),"synth_render","1");
  for(int i=0;i<10000&&!t->synthReady();++i){renderSplit(*t,1);usleep(250);}
  assert(t->synthReady()&&t->synthWorker->audio[t->synthActive].markers.size()==8);
  char state[8192]{};assert(t->formatSynth(state,sizeof(state))>0);auto packet=s3g_thru_json::parse(state);assert(packet.at("slices").number()==8&&packet.at("slice").number()==1);
  t->synthPreviewGain=0;setParam(t.get(),"synth_slice","8");const auto start=t->synthPosition,end=t->synthSliceEnd;assert(start>0&&end>start);
  renderSplit(*t,1);assert(std::abs(t->directPreview[0][0])<1e-7f&&t->synthPosition==start);
  for(int i=0;i<500&&t->synthPreviewWanted;++i)renderSplit(*t,1);
  assert(!t->synthPreviewWanted&&t->synthPosition==end);
  for(int i=0;i<10;++i)renderSplit(*t,1);
  assert(t->synthPreviewGain==0);
  setParam(t.get(),"synth_name","Native bank");setParam(t.get(),"synth_save","1");
  for(int i=0;i<12000&&(!t->synthLastSaved[0]||!t->fileSliceMaps[0].count);++i){renderSplit(*t,1);usleep(250);}
  if(!t->synthLastSaved[0]||t->fileSliceMaps[0].count!=8)std::fprintf(stderr,"Builder save/load: %s / %s / state %d\n",t->synthMessage.data(),t->synthLastSaved.data(),t->sampleLoadState.load());
  assert(t->synthLastSaved[0]&&t->engine.laneLoaded(0)&&t->fileSliceMaps[0].count==8);
  setParam(t.get(),"synth_restore","1");for(int i=0;i<10000&&std::strcmp(t->synthMessage.data(),"RECIPE OPENED");++i){renderSplit(*t,1);usleep(250);}
  assert(!std::strcmp(t->synthMessage.data(),"RECIPE OPENED")&&std::string(t->synthBuildPaths[0].data())==path);
  assert(t->formatSynth(state,sizeof(state))>0&&s3g_thru_json::parse(state).at("primary").string()=="inputquoted.wav");
  t->persistentStateDirty=false;t.reset();std::filesystem::remove_all(dir);
  std::puts("Sample builder native path: explicit render, recipe/UI snapshot, bounded click-safe slice audition, naming, save and lane/marker loading: PASS");
}
