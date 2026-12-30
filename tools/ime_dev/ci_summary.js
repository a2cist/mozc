// A pure helper for a tool-capable JavaScript environment. Pass authenticated
// GitHub API callbacks from the caller. Return bounded diagnostic excerpts only.
(async ({get, getLog, sha, maxErrors = 10}) => {
  if (!/^[a-f0-9]{40}$/.test(sha)) throw new Error("Full commit SHA required");
  maxErrors = Math.max(1, Math.min(10, Math.floor(maxErrors) || 3));
  const response = await get("actions/runs?head_sha=" + sha + "&per_page=100");
  const runs = response.workflow_runs.filter(r => r.head_sha === sha);
  const latest = new Map();
  for (const r of runs) {
    if (!latest.has(r.name) || r.id > latest.get(r.name).id) latest.set(r.name,r);
  }
  const summary = {sha, runs: []};
  for (const name of ["CI for Linux", "CI for Windows", "CI for Lint checks"]) {
    const r = latest.get(name);
    if (!r) {
      summary.runs.push({name, status:"not_observed"});
      continue;
    }
    const item = {name, id:r.id, status:r.status, conclusion:r.conclusion};
    if (r.status === "completed") {
      const jobs = (await get("actions/runs/" + r.id + "/jobs?per_page=100")).jobs;
      const relevant = name === "CI for Windows" ?
        jobs.filter(j => ["build_on_x64","test_on_x64"].includes(j.name)) : jobs;
      item.jobs = relevant.map(j => ({name:j.name, id:j.id, status:j.status,
        conclusion:j.conclusion}));
      for (const job of relevant.filter(j=>j.conclusion === "failure")) {
        const dest = item.jobs.find(j=>j.id===job.id);
        try {
          const log = await getLog(job.id);
          const lines = log.split(/\r?\n/).map(l=>l.replace(/\x1b\[[0-9;]*m/g,""));
          const marked = new Set();
          for (let i=0;i<lines.length;i++) {
            if (/\berror C\d+|\bfatal error|\berror:|\bFAILED\b|\bFailure\b|\bFAIL:|##\[error\]/i.test(lines[i])) {
              marked.add(i);
            }
          }
          const selected = new Set();
          for (const i of [...marked].slice(0,maxErrors)) {
            for(let n=Math.max(0,i-8);n<Math.min(lines.length,i+5);n++) selected.add(n);
          }
          dest.errors = [...selected].sort((a,b)=>a-b).map(i=>lines[i].slice(0,400));
          dest.truncated = marked.size > maxErrors;
        } catch (e) {
          dest.logUnavailable = true;
        }
      }
      if (name === "CI for Windows") {
        const artifacts = await get("actions/runs/"+r.id+"/artifacts?per_page=100");
        item.artifacts = artifacts.artifacts.filter(a=>!a.expired && /x64.*msi/i.test(a.name))
          .map(a=>({name:a.name,id:a.id,size:a.size_in_bytes}));
      }
    }
    summary.runs.push(item);
  }
  return summary;
})
