const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");
const summarize = eval(fs.readFileSync(path.join(__dirname,"ci_summary.js"),"utf8"));
const sha = "a".repeat(40);
const older = "b".repeat(40);
const rows = [
  {id:1,head_sha:older,name:"CI for Linux",status:"completed",conclusion:"success"},
  {id:2,head_sha:sha,name:"CI for Linux",status:"completed",conclusion:"failure"},
  {id:3,head_sha:sha,name:"CI for Windows",status:"completed",conclusion:"cancelled"}
];
const get = async p => {
  if (p.startsWith("actions/runs?")) return {workflow_runs:rows};
  if (p.includes("/2/jobs")) return {jobs:[{id:20,name:"test",status:"completed",conclusion:"failure"}]};
  if (p.includes("/3/jobs")) return {jobs:[{id:30,name:"test_on_x64",status:"completed",conclusion:"cancelled"}]};
  if (p.includes("/3/artifacts")) return {artifacts:[]};
  throw new Error(p);
};
(async()=>{
  const s = await summarize({get,sha,getLog:async()=>["a","src.cc:1: error: bad",...Array(10000).fill("noise")].join("\n")});
  assert.equal(s.runs[0].conclusion,"failure");
  assert.ok(s.runs[0].jobs[0].errors.some(l=>l.includes("error: bad")));
  assert.ok(s.runs[0].jobs[0].errors.length<=13);
  assert.equal(s.runs[1].jobs[0].conclusion,"cancelled");
  assert.equal(s.runs[2].status,"not_observed");
  await assert.rejects(()=>summarize({get,sha:"a",getLog:async()=>""}));
  console.log("CI summary checks passed");
})().catch(e=>{console.error(e);process.exitCode=1});
