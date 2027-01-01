import * as React from 'react';

type Values = Record<string,unknown>;
type Validation = (value:unknown) => string | undefined | null;
type FormOptions = {initialValues?:Values; validation?:Record<string,Validation>; onSubmit:(fields:Values)=>unknown};

/** The native form supplies a complete snapshot on submit, including password fields. */
export function useForm({initialValues={},validation={},onSubmit}:FormOptions) {
  const [values,setValues] = React.useState(initialValues);
  const [errors,setErrors] = React.useState<Record<string,string|undefined>>({});
  const setValidationError = (key:string,message?:string) => setErrors(old=>({...old,[key]:message}));
  function setValue(key:string,value:unknown) {
    setValues(old=>({...old,[key]:value}));
    setValidationError(key);
  }
  const itemProps = new Proxy({}, {get:(_,key) => typeof key==='string' ? {
    id:key, value:values[key], error:errors[key], onChange:(v:unknown)=>setValue(key,v),
  }:undefined});
  function handleSubmit(fields:Values) {
    const current = {...values,...fields};
    const next:Record<string,string> = {};
    for (const [key,validate] of Object.entries(validation)) {
      const error = validate?.(current[key]);
      if (error) next[key]=error;
    }
    setErrors(next);
    if (Object.keys(next).length) return false;
    return onSubmit(current);
  }
  return {values,itemProps,setValue,setValidationError,handleSubmit,
    reset:(next=initialValues)=>{setValues(next);setErrors({});}};
}

/** Raycast's required-field validator accepts false and numeric zero. */
export const FormValidation = {
  Required:(v:unknown)=>v==null || v==='' || (Array.isArray(v) && !v.length) ? 'Required' : undefined,
};

type State = {data?:unknown;error?:unknown;isLoading:boolean};
type Options = {initialData?:unknown;execute?:boolean;keepPreviousData?:boolean;
  onData?:(data:unknown)=>void;onError?:(error:unknown)=>void;onWillExecute?:(args:unknown[])=>void};
type Cache = {get:(key:string)=>unknown;set:(key:string,data:unknown)=>void};
type Mutation = {optimisticUpdate?:(data:unknown)=>unknown;shouldRevalidateAfter?:boolean};

/** Ignore stale callbacks after an argument change or unmount. Function identity
 * alone must not restart a request when the caller uses an inline arrow. */
export function usePromise(fn:(...args:unknown[])=>unknown,args:unknown[]=[],options:Options={},cache?:Cache) {
  const key = JSON.stringify(args);
  const version = React.useRef(0);
  const initial = () => ({data:cache?.get(key) ?? options.initialData,isLoading:options.execute!==false});
  const [state,set] = React.useState<State>(initial);
  async function revalidate() {
    const current = ++version.current;
    set(old=>({...old,isLoading:true}));
    try {
      options.onWillExecute?.(args);
      const data = await fn(...args);
      if (current!==version.current) return;
      cache?.set(key,data);
      set({data,isLoading:false});
      options.onData?.(data);
      return data;
    } catch(error) {
      if (current!==version.current) return;
      set(old=>({...old,error,isLoading:false}));
      options.onError?.(error);
    }
  }
  React.useEffect(()=>{
    if (!options.keepPreviousData) set(initial());
    if (options.execute!==false) void revalidate();
    else set(old=>({...old,isLoading:false}));
    return ()=>{version.current++;};
  },[key,options.execute]);
  async function mutate(update?:Promise<unknown>,mutation:Mutation={}) {
    const current=++version.current;
    if (mutation.optimisticUpdate) set({...state,data:mutation.optimisticUpdate(state.data),isLoading:false});
    try {
      const result=await update;
      if (current===version.current && mutation.shouldRevalidateAfter!==false) await revalidate();
      return result;
    } catch(error) {
      if (current===version.current) set({...state,isLoading:false});
      throw error;
    }
  }
  return {...state,revalidate,mutate};
}
