import CoreAudio
import AudioToolbox
func addr(_ s: AudioObjectPropertySelector,_ sc: AudioObjectPropertyScope)->AudioObjectPropertyAddress{AudioObjectPropertyAddress(mSelector:s,mScope:sc,mElement:0)}
var a=addr(kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal);var n:UInt32=0
let sys=AudioObjectID(kAudioObjectSystemObject)
AudioObjectGetPropertyDataSize(sys,&a,0,nil,&n)
var ids=[AudioDeviceID](repeating:0,count:Int(n)/4);AudioObjectGetPropertyData(sys,&a,0,nil,&n,&ids)
for id in ids{
 var na=addr(kAudioObjectPropertyName,kAudioObjectPropertyScopeGlobal);var s:Unmanaged<CFString>?;var sz=UInt32(8)
 AudioObjectGetPropertyData(id,&na,0,nil,&sz,&s);let name=s?.takeRetainedValue() as String? ?? "?"
 var bf=addr(kAudioDevicePropertyBufferFrameSize,kAudioObjectPropertyScopeGlobal);var f:UInt32=0;sz=4;AudioObjectGetPropertyData(id,&bf,0,nil,&sz,&f)
 print(name,"buffer",f)
 guard name.contains("BlackHole 16") else{continue}
 var la=addr(kAudioDevicePropertyPreferredChannelLayout,kAudioObjectPropertyScopeOutput);sz=0
 AudioObjectGetPropertyDataSize(id,&la,0,nil,&sz);let p=UnsafeMutableRawPointer.allocate(byteCount:Int(sz),alignment:16)
 let e=AudioObjectGetPropertyData(id,&la,0,nil,&sz,p);let l=p.assumingMemoryBound(to:AudioChannelLayout.self)
 print("  err",e,"tag",l.pointee.mChannelLayoutTag>>16,l.pointee.mChannelLayoutTag&0xffff,"desc",l.pointee.mNumberChannelDescriptions)
 let ds=UnsafeMutableAudioChannelLayoutListPointerCompat(l)
 print("  labels",ds)
}
func UnsafeMutableAudioChannelLayoutListPointerCompat(_ l:UnsafeMutablePointer<AudioChannelLayout>)->[UInt32]{
 let c=Int(l.pointee.mNumberChannelDescriptions);let off=MemoryLayout<AudioChannelLayout>.offset(of:\.mChannelDescriptions)!
 let d=(UnsafeMutableRawPointer(l)+off).assumingMemoryBound(to:AudioChannelDescription.self)
 return (0..<c).map{d[$0].mChannelLabel}}
