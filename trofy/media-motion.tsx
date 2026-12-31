declare global {
  var __trofyDisplay: {
    displayMode?:string;
    transition?(ms:number):void;
    photo(key:string,hud:boolean):void;
    hasPhoto?(key:string):boolean;
    prefetchPhoto?(key:string):void;
    video(key:string):boolean;
    control(action:"pause"|"resume"|"rewind"|"forward"|"stop"|"dismiss"):void;
    playing():boolean;
    progress?():{positionMs:number;durationMs:number;paused:boolean;playing:boolean;seeking?:boolean;telemetry?:string;error?:string};
  } | undefined;
}

export {};
