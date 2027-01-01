declare module 'path-browserify' {
  const posix:typeof import('node:path').posix;
  export default posix;
}
declare module 'querystring-es3' {
  const query:typeof import('node:querystring');
  export default query;
}
